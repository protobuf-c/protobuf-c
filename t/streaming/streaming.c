/*
 * Services with streams, called directly (no transport): the four kinds of
 * method, errors, wrong message types, pause and cancel; and pull streams.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "t/streaming/streaming.pb-c.h"

#undef NDEBUG
#include <assert.h>

/* ---- an allocator that counts, to see that every stream is freed ---- */

static int streams_live;

static void *
count_alloc(void *data, size_t size)
{
	(void) data;
	streams_live++;
	return malloc(size);
}

static void
count_free(void *data, void *p)
{
	(void) data;
	streams_live--;
	free(p);
}

static ProtobufCAllocator counting = { count_alloc, count_free, NULL };

/* ---- a consumer of responses that notes what it gets ---- */

typedef struct {
	int n, sum, ended, errors, destroyed;
	ProtobufCErrorCode code;
	int cancel_after;		/* ask to cancel at this many (0: never) */
	int pause_after;		/* pause at this many (0: never) */
} Sink;

static void
sink_message(ProtobufCPushStream *s, const ProtobufCMessage *m)
{
	Sink *k = s->consumer_data;

	assert(!k->ended && !k->errors);
	k->n++;
	k->sum += ((const Streaming__Rsp *) m)->n;
	if (k->n == k->pause_after)
		protobuf_c_push_stream_pause(s, 1);
	if (k->n == k->cancel_after)
		protobuf_c_push_stream_cancel(s);
}

static void
sink_end(ProtobufCPushStream *s)
{
	((Sink *) s->consumer_data)->ended++;
}

static void
sink_error(ProtobufCPushStream *s, const ProtobufCError *e)
{
	Sink *k = s->consumer_data;

	k->errors++;
	k->code = e->code;
}

static void
sink_destroy(ProtobufCPushStream *s)
{
	((Sink *) s->consumer_data)->destroyed++;
}

static ProtobufCPushStream *
sink_stream(Sink *k)
{
	ProtobufCPushStream *s;

	s = protobuf_c_push_stream_alloc(&streaming__rsp__descriptor,
					 &counting);
	assert(s != NULL);
	s->message = sink_message;
	s->end = sink_end;
	s->error = sink_error;
	s->consumer_data = k;
	s->consumer_destroy = sink_destroy;
	return s;
}

static ProtobufCPushStream *
request_stream(void)
{
	ProtobufCPushStream *s;

	s = protobuf_c_push_stream_alloc(&streaming__req__descriptor,
					 &counting);
	assert(s != NULL);
	return s;
}

/* ---- the unary outcome ---- */

typedef struct {
	int calls, value;
	ProtobufCErrorCode code;
} Outcome;

static void
on_rsp(const Streaming__Rsp *r, const ProtobufCError *e, void *data)
{
	Outcome *o = data;

	assert((r == NULL) != (e == NULL));
	o->calls++;
	if (r != NULL)
		o->value = r->n;
	else
		o->code = e->code;
}

/* ---- the service ---- */

static const ProtobufCError negative =
	PROTOBUF_C_ERROR_MAKE(PROTOBUF_C_ERROR_INVALID_ARGUMENT, "negative");
static const ProtobufCError cancelled =
	PROTOBUF_C_ERROR_MAKE(PROTOBUF_C_ERROR_CANCELLED, NULL);

static void
my_unary(Streaming__Counter_AsyncSvc *s, const Streaming__Req *in,
	 Streaming__Rsp_AsyncSvcClosure cl, void *d)
{
	Streaming__Rsp rsp = STREAMING__RSP__INIT;
	(void) s;

	if (in->n < 0) {
		cl(NULL, &negative, d);
		return;
	}
	rsp.n = in->n + 1;
	cl(&rsp, NULL, d);
}

/* a server-streaming producer's state, which pause() and cancel() act on */
typedef struct {
	int paused, cancel_asked, next;
} Producer;

static int producers_freed;

static void
producer_pause(ProtobufCPushStream *s, protobuf_c_boolean is_paused)
{
	((Producer *) s->producer_data)->paused = is_paused;
}

static void
producer_cancel(ProtobufCPushStream *s)
{
	((Producer *) s->producer_data)->cancel_asked = 1;
}

static void
producer_destroy(ProtobufCPushStream *s)
{
	producers_freed++;
	free(s->producer_data);
}

/* the paused stream, for the test to resume */
static ProtobufCPushStream *held;

static void
count_down(ProtobufCPushStream *responses)
{
	Producer *w = responses->producer_data;

	for (; w->next > 0; w->next--) {
		Streaming__Rsp rsp = STREAMING__RSP__INIT;

		if (w->cancel_asked) {
			protobuf_c_push_stream_error(responses, &cancelled);
			return;
		}
		if (w->paused) {
			held = responses;
			return;
		}
		rsp.n = w->next;
		assert(protobuf_c_push_stream_message(responses, &rsp.base));
	}
	protobuf_c_push_stream_end(responses);
}

/* server streaming: n, n-1, ..., 1 */
static void
my_down(Streaming__Counter_AsyncSvc *s, const Streaming__Req *in,
	ProtobufCPushStream *responses)
{
	Producer *w;
	(void) s;

	if (in->n < 0) {
		protobuf_c_push_stream_error(responses, &negative);
		return;
	}
	w = calloc(1, sizeof(*w));
	assert(w != NULL);
	w->next = in->n;
	responses->pause = producer_pause;
	responses->cancel = producer_cancel;
	responses->producer_data = w;
	responses->producer_destroy = producer_destroy;
	count_down(responses);
}

/* client streaming: the sum, if all of it arrives */
typedef struct {
	Streaming__Rsp_AsyncSvcClosure cl;
	void *d;
	int sum;
} Upload;

static int uploads_committed, uploads_abandoned, uploads_freed;

static void
upload_message(ProtobufCPushStream *s, const ProtobufCMessage *m)
{
	((Upload *) s->consumer_data)->sum += ((const Streaming__Req *) m)->n;
}

static void
upload_end(ProtobufCPushStream *s)
{
	Upload *u = s->consumer_data;
	Streaming__Rsp rsp = STREAMING__RSP__INIT;

	uploads_committed++;
	rsp.n = u->sum;
	u->cl(&rsp, NULL, u->d);
}

static void
upload_error(ProtobufCPushStream *s, const ProtobufCError *e)
{
	Upload *u = s->consumer_data;

	uploads_abandoned++;
	u->cl(NULL, e, u->d);
}

static void
upload_destroy(ProtobufCPushStream *s)
{
	uploads_freed++;
	free(s->consumer_data);
}

/* a method that rejects its uploads outright */
static int reject_uploads;

static void
my_up(Streaming__Counter_AsyncSvc *s, ProtobufCPushStream *requests,
      Streaming__Rsp_AsyncSvcClosure cl, void *d)
{
	Upload *u;
	(void) s;

	if (reject_uploads) {
		protobuf_c_push_stream_discard(requests);
		cl(NULL, &negative, d);
		return;
	}
	u = calloc(1, sizeof(*u));
	assert(u != NULL);
	u->cl = cl;
	u->d = d;
	requests->message = upload_message;
	requests->end = upload_end;
	requests->error = upload_error;
	requests->consumer_data = u;
	requests->consumer_destroy = upload_destroy;
}

/* bidirectional: each request is answered with its double */
static void
echo_message(ProtobufCPushStream *s, const ProtobufCMessage *m)
{
	Streaming__Rsp rsp = STREAMING__RSP__INIT;

	rsp.n = 2 * ((const Streaming__Req *) m)->n;
	protobuf_c_push_stream_message(s->consumer_data, &rsp.base);
}

static void
echo_end(ProtobufCPushStream *s)
{
	protobuf_c_push_stream_end(s->consumer_data);
}

static void
echo_error(ProtobufCPushStream *s, const ProtobufCError *e)
{
	protobuf_c_push_stream_error(s->consumer_data, e);
}

static void
my_both(Streaming__Counter_AsyncSvc *s, ProtobufCPushStream *requests,
	ProtobufCPushStream *responses)
{
	(void) s;
	requests->message = echo_message;
	requests->end = echo_end;
	requests->error = echo_error;
	requests->consumer_data = responses;
}

/* ---- the tests ---- */

static void
test_descriptor(void)
{
	const ProtobufCSvcDescriptor *d = &streaming__counter__svc_descriptor;
	static const unsigned want[] = {
		0,
		PROTOBUF_C_METHOD_OUTPUT_STREAMING,
		PROTOBUF_C_METHOD_INPUT_STREAMING,
		PROTOBUF_C_METHOD_INPUT_STREAMING |
			PROTOBUF_C_METHOD_OUTPUT_STREAMING
	};
	unsigned i;

	assert(d->service == &streaming__counter__descriptor);
	assert(d->service->n_methods == 4);
	for (i = 0; i < 4; i++)
		assert(protobuf_c_svc_descriptor_method_flags(d, i) == want[i]);
}

static void
test_unary(ProtobufCAsyncSvc *s)
{
	Streaming__Req req = STREAMING__REQ__INIT;
	Outcome o = { 0, 0, PROTOBUF_C_ERROR_OK };

	req.n = 41;
	streaming__counter__async_svc__unary(s, &req, on_rsp, &o);
	assert(o.calls == 1 && o.value == 42);
	req.n = -1;
	streaming__counter__async_svc__unary(s, &req, on_rsp, &o);
	assert(o.calls == 2 && o.code == PROTOBUF_C_ERROR_INVALID_ARGUMENT);
}

static void
test_server_streaming(ProtobufCAsyncSvc *s)
{
	Streaming__Req req = STREAMING__REQ__INIT;

	{
		Sink k = { 0 };

		req.n = 4;
		producers_freed = 0;
		streaming__counter__async_svc__down(s, &req, sink_stream(&k));
		assert(k.n == 4 && k.sum == 10 && k.ended == 1 && !k.errors);
		assert(k.destroyed == 1 && producers_freed == 1);
	}
	{
		Sink k = { 0 };

		req.n = -1;
		producers_freed = 0;
		streaming__counter__async_svc__down(s, &req, sink_stream(&k));
		assert(k.n == 0 && !k.ended && k.errors == 1);
		assert(k.code == PROTOBUF_C_ERROR_INVALID_ARGUMENT);
		assert(k.destroyed == 1);
		assert(producers_freed == 0);	/* there was none */
	}
	{	/* the consumer asks to cancel */
		Sink k = { 0 };

		k.cancel_after = 2;
		req.n = 100;
		producers_freed = 0;
		streaming__counter__async_svc__down(s, &req, sink_stream(&k));
		assert(k.n == 2 && !k.ended && k.errors == 1);
		assert(k.code == PROTOBUF_C_ERROR_CANCELLED);
		assert(k.destroyed == 1 && producers_freed == 1);
	}
	{	/* the consumer pauses, and later resumes */
		Sink k = { 0 };
		ProtobufCPushStream *responses;

		k.pause_after = 3;
		req.n = 5;
		producers_freed = 0;
		responses = sink_stream(&k);
		streaming__counter__async_svc__down(s, &req, responses);
		assert(k.n == 3 && !k.ended && !k.errors);
		assert(k.destroyed == 0 && producers_freed == 0);
		assert(held == responses);
		protobuf_c_push_stream_pause(responses, 0);
		count_down(held);
		assert(k.n == 5 && k.ended == 1);
		assert(k.destroyed == 1 && producers_freed == 1);
	}
	assert(streams_live == 0);
}

static void
test_client_streaming(ProtobufCAsyncSvc *s)
{
	Streaming__Req req = STREAMING__REQ__INIT;
	Streaming__Rsp wrong = STREAMING__RSP__INIT;
	Outcome o = { 0, 0, PROTOBUF_C_ERROR_OK };
	ProtobufCPushStream *up;
	int i;

	up = request_stream();
	streaming__counter__async_svc__up(s, up, on_rsp, &o);
	/* a message of the wrong type is refused */
	assert(!protobuf_c_push_stream_message(up, &wrong.base));
	for (i = 1; i <= 3; i++) {
		req.n = i;
		assert(protobuf_c_push_stream_message(up, &req.base));
	}
	assert(o.calls == 0);
	protobuf_c_push_stream_end(up);
	assert(o.calls == 1 && o.value == 6);
	assert(uploads_committed == 1 && uploads_abandoned == 0);

	/* an upload that fails is never mistaken for a complete one */
	up = request_stream();
	streaming__counter__async_svc__up(s, up, on_rsp, &o);
	protobuf_c_push_stream_message(up, &req.base);
	protobuf_c_push_stream_error(up, &cancelled);
	assert(o.calls == 2 && o.code == PROTOBUF_C_ERROR_CANCELLED);
	assert(uploads_committed == 1 && uploads_abandoned == 1);
	assert(uploads_freed == 2);

	/* rejected at once: the caller still writes and finishes */
	reject_uploads = 1;
	up = request_stream();
	streaming__counter__async_svc__up(s, up, on_rsp, &o);
	assert(o.calls == 3 && o.code == PROTOBUF_C_ERROR_INVALID_ARGUMENT);
	assert(protobuf_c_push_stream_message(up, &req.base));
	protobuf_c_push_stream_end(up);
	assert(o.calls == 3);
	reject_uploads = 0;

	/* a stream never used */
	protobuf_c_push_stream_free(request_stream());
	assert(streams_live == 0);
}

static void
test_bidi(ProtobufCAsyncSvc *s)
{
	Streaming__Req req = STREAMING__REQ__INIT;
	Sink k = { 0 }, f = { 0 };
	ProtobufCPushStream *both;

	both = request_stream();
	streaming__counter__async_svc__both(s, both, sink_stream(&k));
	req.n = 5;
	protobuf_c_push_stream_message(both, &req.base);
	assert(k.n == 1 && k.sum == 10 && !k.ended);
	protobuf_c_push_stream_end(both);
	assert(k.ended == 1 && !k.errors && k.destroyed == 1);

	both = request_stream();
	streaming__counter__async_svc__both(s, both, sink_stream(&f));
	protobuf_c_push_stream_error(both, &cancelled);
	assert(f.errors == 1 && f.code == PROTOBUF_C_ERROR_CANCELLED);
	assert(streams_live == 0);
}

/* ---- pull streams ---- */

/* a producer of the numbers n..1, perhaps blocking before each */
typedef struct {
	int next, blocks, blocked, fail_at_end;
	int live, destroyed;
} Source;

static ProtobufCPullResult
source_get(ProtobufCPullStream *s, ProtobufCMessage **m, ProtobufCError *e)
{
	Source *src = s->producer_data;
	Streaming__Rsp *rsp;

	if (src->blocks && !src->blocked) {
		src->blocked = 1;
		return PROTOBUF_C_PULL_BLOCKED;
	}
	src->blocked = 0;
	if (src->next == 0) {
		if (!src->fail_at_end)
			return PROTOBUF_C_PULL_END;
		e->code = PROTOBUF_C_ERROR_DATA_LOSS;
		e->message = "truncated";
		return PROTOBUF_C_PULL_ERROR;
	}
	rsp = malloc(sizeof(*rsp));
	assert(rsp != NULL);
	streaming__rsp__init(rsp);
	rsp->n = src->next--;
	src->live++;
	*m = &rsp->base;
	return PROTOBUF_C_PULL_MESSAGE;
}

static void
source_free_message(ProtobufCPullStream *s, ProtobufCMessage *m)
{
	((Source *) s->producer_data)->live--;
	free(m);
}

static void
source_destroy(ProtobufCPullStream *s)
{
	((Source *) s->producer_data)->destroyed++;
}

static ProtobufCPullStream *
source_stream(Source *src)
{
	ProtobufCPullStream *s;

	s = protobuf_c_pull_stream_alloc(&streaming__rsp__descriptor,
					 &counting);
	assert(s != NULL);
	s->get_message = source_get;
	s->free_message = source_free_message;
	s->producer_data = src;
	s->producer_destroy = source_destroy;
	return s;
}

static int times_ready;

static void
note_ready(ProtobufCPullStream *s)
{
	(void) s;
	times_ready++;
}

static void
close_when_ready(ProtobufCPullStream *s)
{
	protobuf_c_pull_stream_close(s);
}

/* take what there is, adding it up; returns why it stopped */
static ProtobufCPullResult
drain(ProtobufCPullStream *s, int *sum, ProtobufCError *e)
{
	ProtobufCPullResult r;
	ProtobufCMessage *m;

	while ((r = protobuf_c_pull_stream_get_message(s, &m, e)) ==
	       PROTOBUF_C_PULL_MESSAGE) {
		*sum += ((Streaming__Rsp *) m)->n;
		protobuf_c_pull_stream_free_message(s, m);
	}
	assert(m == NULL);
	return r;
}

static void
test_pull(void)
{
	ProtobufCError e;
	ProtobufCPullStream *s;
	ProtobufCPullResult r;
	int sum;

	{	/* like a file: never blocks */
		Source src = { 4, 0, 0, 0, 0, 0 };

		sum = 0;
		s = source_stream(&src);
		assert(drain(s, &sum, &e) == PROTOBUF_C_PULL_END);
		assert(sum == 10 && e.code == PROTOBUF_C_ERROR_OK);
		protobuf_c_pull_stream_close(s);
		assert(src.destroyed == 1 && src.live == 0);
	}
	{	/* a failure is not an end */
		Source src = { 2, 0, 0, 1, 0, 0 };

		sum = 0;
		s = source_stream(&src);
		assert(drain(s, &sum, &e) == PROTOBUF_C_PULL_ERROR);
		assert(sum == 3 && e.code == PROTOBUF_C_ERROR_DATA_LOSS);
		assert(strcmp(e.message, "truncated") == 0);
		protobuf_c_pull_stream_close(s);
	}
	{	/* blocking, with the test standing in for the event */
		Source src = { 3, 1, 0, 0, 0, 0 };

		sum = 0;
		times_ready = 0;
		s = source_stream(&src);
		s->ready = note_ready;
		while ((r = drain(s, &sum, &e)) == PROTOBUF_C_PULL_BLOCKED)
			protobuf_c_pull_stream_ready(s);
		assert(r == PROTOBUF_C_PULL_END && sum == 6);
		assert(times_ready == 4);
		protobuf_c_pull_stream_close(s);
	}
	{	/* the consumer gives up from inside ready() */
		Source src = { 3, 1, 0, 0, 0, 0 };

		sum = 0;
		s = source_stream(&src);
		s->ready = close_when_ready;
		assert(drain(s, &sum, &e) == PROTOBUF_C_PULL_BLOCKED);
		protobuf_c_pull_stream_ready(s);
		assert(src.destroyed == 1);
	}

	/* a stream never used */
	protobuf_c_pull_stream_free(protobuf_c_pull_stream_alloc(
		&streaming__rsp__descriptor, &counting));
	assert(streams_live == 0);
}

/*
 * The old service types, generated as in protobuf-c 1.x for the same service:
 * `stream` is ignored, so every method takes one input and gives one response.
 */
static int old_calls;

static void
old_reply(const Streaming__Req *in, Streaming__Rsp_Closure cl, void *d)
{
	Streaming__Rsp rsp = STREAMING__RSP__INIT;

	old_calls++;
	rsp.n = in->n * 10;
	cl(&rsp, d);
}

static void
old_unary(Streaming__Counter_Service *s, const Streaming__Req *in,
	  Streaming__Rsp_Closure cl, void *d)
{
	(void) s;
	old_reply(in, cl, d);
}

static void
old_down(Streaming__Counter_Service *s, const Streaming__Req *in,
	 Streaming__Rsp_Closure cl, void *d)
{
	(void) s;
	old_reply(in, cl, d);
}

static void
old_up(Streaming__Counter_Service *s, const Streaming__Req *in,
       Streaming__Rsp_Closure cl, void *d)
{
	(void) s;
	old_reply(in, cl, d);
}

static void
old_both(Streaming__Counter_Service *s, const Streaming__Req *in,
	 Streaming__Rsp_Closure cl, void *d)
{
	(void) s;
	old_reply(in, cl, d);
}

static void
old_on_rsp(const Streaming__Rsp *rsp, void *d)
{
	*(int *) d = rsp->n;
}

static void
test_old_service(void)
{
	Streaming__Counter_Service svc = STREAMING__COUNTER__INIT(old_);
	Streaming__Req req = STREAMING__REQ__INIT;
	int got = 0;

	req.n = 4;
	/* the descriptor is the 1.x one: a method has just a name and two types */
	assert(sizeof(ProtobufCMethodDescriptor) ==
	       sizeof(const char *) + 2 * sizeof(const void *));
	assert(streaming__counter__descriptor.n_methods == 4);
	/* all four are called alike, whatever the .proto says */
	streaming__counter__unary(&svc.base, &req, old_on_rsp, &got);
	assert(got == 40);
	got = 0;
	streaming__counter__down(&svc.base, &req, old_on_rsp, &got);
	assert(got == 40);
	got = 0;
	streaming__counter__up(&svc.base, &req, old_on_rsp, &got);
	assert(got == 40);
	got = 0;
	streaming__counter__both(&svc.base, &req, old_on_rsp, &got);
	assert(got == 40 && old_calls == 4);
}

/* The default allocator, discarding a stream, and a stream that has failed. */
static void
test_more_streams(void)
{
	ProtobufCPushStream *ps;
	ProtobufCPullStream *pl;
	ProtobufCMessage *m;
	ProtobufCError e;
	ProtobufCError failure =
		PROTOBUF_C_ERROR_MAKE(PROTOBUF_C_ERROR_UNAVAILABLE, "gone");
	Streaming__Rsp rsp = STREAMING__RSP__INIT;

	/* NULL allocator: malloc and free */
	protobuf_c_push_stream_free(
		protobuf_c_push_stream_alloc(&streaming__rsp__descriptor, NULL));
	protobuf_c_pull_stream_free(
		protobuf_c_pull_stream_alloc(&streaming__rsp__descriptor, NULL));

	/* a discarding stream accepts anything, and is released by its end */
	ps = protobuf_c_push_stream_alloc(&streaming__rsp__descriptor, &counting);
	protobuf_c_push_stream_discard(ps);
	rsp.n = 3;
	assert(protobuf_c_push_stream_message(ps, &rsp.base));
	protobuf_c_push_stream_error(ps, &cancelled);
	ps = protobuf_c_push_stream_alloc(&streaming__rsp__descriptor, &counting);
	protobuf_c_push_stream_discard(ps);
	protobuf_c_push_stream_end(ps);
	assert(streams_live == 0);

	/* a stream that fails at once, with and without a text; its messages
	 * (there are none) are released through it */
	pl = protobuf_c_pull_stream_alloc_failed(&streaming__rsp__descriptor,
						 NULL, &failure);
	assert(pl != NULL);
	assert(protobuf_c_pull_stream_get_message(pl, &m, &e) ==
	       PROTOBUF_C_PULL_ERROR);
	assert(e.code == PROTOBUF_C_ERROR_UNAVAILABLE &&
	       strcmp(e.message, "gone") == 0);
	protobuf_c_pull_stream_free_message(pl, &rsp.base);
	protobuf_c_pull_stream_close(pl);
	failure.message = NULL;
	pl = protobuf_c_pull_stream_alloc_failed(&streaming__rsp__descriptor,
						 NULL, &failure);
	assert(protobuf_c_pull_stream_get_message(pl, &m, &e) ==
	       PROTOBUF_C_PULL_ERROR && e.code == PROTOBUF_C_ERROR_UNAVAILABLE);
	protobuf_c_pull_stream_close(pl);
}

/* The generated init and destroy of the new service types, and of the old. */
static int svc_destroyed, old_destroyed;

static void
svc_destroy_hook(Streaming__Counter_AsyncSvc *s)
{
	(void) s;
	svc_destroyed++;
}

static void
old_destroy_hook(Streaming__Counter_Service *s)
{
	(void) s;
	old_destroyed++;
}

static void
test_init_and_destroy(void)
{
	Streaming__Counter_AsyncSvc svc;
	Streaming__Counter_Service old;
	Streaming__Req req = STREAMING__REQ__INIT;
	int got = 0;

	streaming__counter__async_svc_init(&svc, svc_destroy_hook);
	assert(svc.base.descriptor == &streaming__counter__svc_descriptor);
	svc.unary = my_unary;
	test_unary(&svc.base);
	protobuf_c_async_svc_destroy(&svc.base);
	assert(svc_destroyed == 1);

	streaming__counter__init(&old, old_destroy_hook);
	assert(old.base.descriptor == &streaming__counter__descriptor);
	old.unary = old_unary;
	req.n = 2;
	streaming__counter__unary(&old.base, &req, old_on_rsp, &got);
	assert(got == 20);
	protobuf_c_service_destroy(&old.base);
	assert(old_destroyed == 1);
}

int
main(void)
{
	Streaming__Counter_AsyncSvc svc = STREAMING__COUNTER__ASYNC_SVC_INIT(my_);
	ProtobufCAsyncSvc *s = &svc.base;

	test_descriptor();
	test_old_service();
	test_unary(s);
	test_server_streaming(s);
	test_client_streaming(s);
	test_bidi(s);
	test_pull();
	test_more_streams();
	test_init_and_destroy();
	puts("streaming: ok");
	return 0;
}
