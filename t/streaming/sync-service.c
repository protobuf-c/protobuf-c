/*
 * Synchronous services, called directly: the four kinds of method, errors,
 * and the checks that the helpers make.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "t/streaming/streaming.pb-c.h"

#undef NDEBUG
#include <assert.h>

static int responses_live;	/* made and not yet released */
static int streams_closed, requests_closed;

static Streaming__Rsp *
new_rsp(int n)
{
	Streaming__Rsp *r = malloc(sizeof(*r));

	streaming__rsp__init(r);
	r->n = n;
	responses_live++;
	return r;
}

/* ---- a pull stream of Reqs, which may fail at the end; the callee closes it
 * (so, counts) ---- */

typedef struct {
	int n, i, fail;
} Counting;

static ProtobufCPullResult
req_get(ProtobufCPullStream *s, ProtobufCMessage **m, ProtobufCError *e)
{
	Counting *c = s->producer_data;
	Streaming__Req *r;

	if (c->i == c->n) {
		if (!c->fail)
			return PROTOBUF_C_PULL_END;
		e->code = PROTOBUF_C_ERROR_DATA_LOSS;
		e->message = "damaged";
		return PROTOBUF_C_PULL_ERROR;
	}
	r = malloc(sizeof(*r));
	streaming__req__init(r);
	r->n = ++c->i;
	*m = &r->base;
	return PROTOBUF_C_PULL_MESSAGE;
}

static void
req_free(ProtobufCPullStream *s, ProtobufCMessage *m)
{
	(void) s;
	free(m);
}

static void
req_destroy(ProtobufCPullStream *s)
{
	free(s->producer_data);
	requests_closed++;
}

/* requests 1..n; `fail` ends them with an error instead of END */
static ProtobufCPullStream *
requests_stream(int n, int fail)
{
	ProtobufCPullStream *s =
		protobuf_c_pull_stream_alloc(&streaming__req__descriptor, NULL);
	Counting *c = calloc(1, sizeof(*c));

	c->n = n;
	c->fail = fail;
	s->get_message = req_get;
	s->free_message = req_free;
	s->producer_data = c;
	s->producer_destroy = req_destroy;
	return s;
}

/* ---- the responses a service gives: from an array, or from requests ---- */

typedef struct {
	int n, i;
	int times;			/* >0: response = request * times */
	ProtobufCPullStream *requests;	/* closed with the stream */
} Source;

static ProtobufCPullResult
rsp_get(ProtobufCPullStream *s, ProtobufCMessage **m, ProtobufCError *e)
{
	Source *c = s->producer_data;
	int v;

	if (c->requests != NULL) {
		ProtobufCMessage *req;
		ProtobufCPullResult r = protobuf_c_pull_stream_get_message(
			c->requests, &req, e);

		if (r != PROTOBUF_C_PULL_MESSAGE)
			return r;
		v = ((Streaming__Req *) req)->n * c->times;
		protobuf_c_pull_stream_free_message(c->requests, req);
	} else {
		if (c->i == c->n)
			return PROTOBUF_C_PULL_END;
		v = ++c->i;
	}
	*m = &new_rsp(v)->base;
	return PROTOBUF_C_PULL_MESSAGE;
}

static void
rsp_free(ProtobufCPullStream *s, ProtobufCMessage *m)
{
	(void) s;
	responses_live--;
	free(m);
}

static void
rsp_destroy(ProtobufCPullStream *s)
{
	Source *c = s->producer_data;

	if (c->requests != NULL)
		protobuf_c_pull_stream_close(c->requests);
	free(c);
	streams_closed++;
}

static ProtobufCPullStream *
responses_stream(int n, int times, ProtobufCPullStream *requests)
{
	ProtobufCPullStream *s =
		protobuf_c_pull_stream_alloc(&streaming__rsp__descriptor, NULL);
	Source *c = calloc(1, sizeof(*c));

	c->n = n;
	c->times = times;
	c->requests = requests;
	s->get_message = rsp_get;
	s->free_message = rsp_free;
	s->producer_data = c;
	s->producer_destroy = rsp_destroy;
	return s;
}

/* ---- the service ---- */

/* a detail that a handler adds to its error */
static int details_destroyed;

static void
detail_destroy(const ProtobufCErrorDetailKey *key, void *data)
{
	(void) key;
	(void) data;
	details_destroyed++;
}

static const ProtobufCErrorDetailKey detail_key = {
	"test", detail_destroy, NULL, 0, NULL
};
static char detail_data[] = "detail";

static Streaming__Rsp *
my_unary(Streaming__Counter_SyncSvc *s, const Streaming__Req *in,
	 ProtobufCError *error)
{
	(void) s;
	if (in->n < 0) {
		error->code = PROTOBUF_C_ERROR_NOT_FOUND;
		error->message = "negative";	/* need not outlive this call */
		protobuf_c_error_add_detail(error, &detail_key, detail_data);
		return NULL;
	}
	if (in->n == 1000)
		return NULL;			/* no response, no error */
	return new_rsp(in->n * 2);
}

static ProtobufCPullStream *
my_down(Streaming__Counter_SyncSvc *s, const Streaming__Req *in)
{
	(void) s;
	if (in->n == 99) {
		ProtobufCError e =
			PROTOBUF_C_ERROR_MAKE(PROTOBUF_C_ERROR_NOT_FOUND, "no 99");

		return protobuf_c_pull_stream_alloc_failed(
			&streaming__rsp__descriptor, NULL, &e);
	}
	if (in->n < 0)
		return NULL;			/* the library turns it into INTERNAL */
	return responses_stream(in->n, 0, NULL);
}

static Streaming__Rsp *
my_up(Streaming__Counter_SyncSvc *s, ProtobufCPullStream *requests,
      ProtobufCError *error)
{
	int sum = 0;
	Streaming__Rsp *rsp = NULL;

	(void) s;
	for (;;) {
		ProtobufCMessage *m;
		ProtobufCError e;
		ProtobufCPullResult r = protobuf_c_pull_stream_get_message(
			requests, &m, &e);

		if (r == PROTOBUF_C_PULL_MESSAGE) {
			sum += ((Streaming__Req *) m)->n;
			protobuf_c_pull_stream_free_message(requests, m);
			continue;
		}
		if (r == PROTOBUF_C_PULL_END)
			rsp = new_rsp(sum);
		else {
			error->code = e.code;
			error->message = e.message;
		}
		break;
	}
	protobuf_c_pull_stream_close(requests);
	return rsp;
}

static ProtobufCPullStream *
my_both(Streaming__Counter_SyncSvc *s, ProtobufCPullStream *requests)
{
	(void) s;
	return responses_stream(0, 10, requests);
}

static int frees_by_service;

static void
my_free_message(ProtobufCSyncSvc *s, ProtobufCMessage *m)
{
	(void) s;
	frees_by_service++;
	responses_live--;
	free(m);
}

/* ---- the tests ---- */

static void
test_unary(ProtobufCSyncSvc *svc)
{
	Streaming__Req in = STREAMING__REQ__INIT;
	ProtobufCError err = PROTOBUF_C_ERROR_INIT;
	Streaming__Rsp *rsp;

	in.n = 21;
	rsp = streaming__counter__sync_svc__unary(svc, &in, &err);
	assert(rsp != NULL && rsp->n == 42);
	assert(err.code == PROTOBUF_C_ERROR_OK && err.message == NULL);
	protobuf_c_sync_svc_free_message(svc, rsp);

	in.n = -1;
	rsp = streaming__counter__sync_svc__unary(svc, &in, &err);
	assert(rsp == NULL && err.code == PROTOBUF_C_ERROR_NOT_FOUND);
	assert(strcmp(err.message, "negative") == 0);
	assert(protobuf_c_error_get_detail(&err, &detail_key) == detail_data);
	assert(details_destroyed == 0);
	protobuf_c_error_clear(&err);
	assert(details_destroyed == 1);
	assert(err.code == PROTOBUF_C_ERROR_OK && err.message == NULL);

	in.n = 1000;
	rsp = streaming__counter__sync_svc__unary(svc, &in, &err);
	assert(rsp == NULL && err.code == PROTOBUF_C_ERROR_INTERNAL);
	protobuf_c_error_clear(&err);

	/* the error may be left out; the response may be NULL to free */
	in.n = -1;
	assert(streaming__counter__sync_svc__unary(svc, &in, NULL) == NULL);
	assert(details_destroyed == 2);
	protobuf_c_sync_svc_free_message(svc, NULL);
}

static void
test_down(ProtobufCSyncSvc *svc)
{
	Streaming__Req in = STREAMING__REQ__INIT;
	ProtobufCPullStream *s;
	ProtobufCMessage *m;
	ProtobufCError e;
	int sum = 0, n = 0;

	in.n = 4;
	s = streaming__counter__sync_svc__down(svc, &in);
	assert(s != NULL);
	while (protobuf_c_pull_stream_get_message(s, &m, &e) ==
	       PROTOBUF_C_PULL_MESSAGE) {
		n++;
		sum += ((Streaming__Rsp *) m)->n;
		protobuf_c_pull_stream_free_message(s, m);
	}
	assert(n == 4 && sum == 10);
	protobuf_c_pull_stream_close(s);

	in.n = 99;			/* a stream that fails at once */
	s = streaming__counter__sync_svc__down(svc, &in);
	assert(protobuf_c_pull_stream_get_message(s, &m, &e) ==
	       PROTOBUF_C_PULL_ERROR);
	assert(e.code == PROTOBUF_C_ERROR_NOT_FOUND &&
	       strcmp(e.message, "no 99") == 0);
	protobuf_c_pull_stream_close(s);

	in.n = -1;			/* the method gave none */
	s = streaming__counter__sync_svc__down(svc, &in);
	assert(protobuf_c_pull_stream_get_message(s, &m, &e) ==
	       PROTOBUF_C_PULL_ERROR);
	assert(e.code == PROTOBUF_C_ERROR_INTERNAL);
	protobuf_c_pull_stream_close(s);

	in.n = 3;			/* closing early cancels */
	s = streaming__counter__sync_svc__down(svc, &in);
	assert(protobuf_c_pull_stream_get_message(s, &m, &e) ==
	       PROTOBUF_C_PULL_MESSAGE);
	protobuf_c_pull_stream_free_message(s, m);
	protobuf_c_pull_stream_close(s);
}

static void
test_up(ProtobufCSyncSvc *svc)
{
	ProtobufCError err;
	Streaming__Rsp *rsp;
	int before = requests_closed;

	rsp = streaming__counter__sync_svc__up(svc, requests_stream(5, 0), &err);
	assert(rsp != NULL && rsp->n == 15 && err.code == PROTOBUF_C_ERROR_OK);
	protobuf_c_sync_svc_free_message(svc, rsp);
	assert(requests_closed == before + 1);

	rsp = streaming__counter__sync_svc__up(svc, requests_stream(3, 1), &err);
	assert(rsp == NULL && err.code == PROTOBUF_C_ERROR_DATA_LOSS);
	assert(strcmp(err.message, "damaged") == 0);	/* copied: the stream is gone */
	protobuf_c_error_clear(&err);
	assert(requests_closed == before + 2);
}

static void
test_both(ProtobufCSyncSvc *svc)
{
	ProtobufCPullStream *s = streaming__counter__sync_svc__both(svc,
						requests_stream(3, 0));
	ProtobufCMessage *m;
	ProtobufCError e;
	int sum = 0, before = requests_closed;

	while (protobuf_c_pull_stream_get_message(s, &m, &e) ==
	       PROTOBUF_C_PULL_MESSAGE) {
		sum += ((Streaming__Rsp *) m)->n;
		protobuf_c_pull_stream_free_message(s, m);
	}
	assert(sum == 60);
	protobuf_c_pull_stream_close(s);
	assert(requests_closed == before + 1);

	/* the requests fail: so do the responses */
	s = streaming__counter__sync_svc__both(svc, requests_stream(2, 1));
	assert(protobuf_c_pull_stream_get_message(s, &m, &e) ==
	       PROTOBUF_C_PULL_MESSAGE);
	protobuf_c_pull_stream_free_message(s, m);
	assert(protobuf_c_pull_stream_get_message(s, &m, &e) ==
	       PROTOBUF_C_PULL_MESSAGE);
	protobuf_c_pull_stream_free_message(s, m);
	assert(protobuf_c_pull_stream_get_message(s, &m, &e) ==
	       PROTOBUF_C_PULL_ERROR && e.code == PROTOBUF_C_ERROR_DATA_LOSS);
	protobuf_c_pull_stream_close(s);
}

static void
test_checks(ProtobufCSyncSvc *svc)
{
	/* a service of another kind (here: the helper is given the wrong one) */
	Streaming__Other_SyncSvc other = { STREAMING__OTHER__SYNC_SVC_BASE_INIT };
	Streaming__Req in = STREAMING__REQ__INIT;
	ProtobufCError err;
	ProtobufCSyncCallResult result = { { PROTOBUF_C_ERROR_OK, NULL }, NULL };
	ProtobufCSyncInvokeData data = { sizeof(data), 0,
		(const ProtobufCMessage *) &in, NULL, &result, NULL };
	ProtobufCPullStream *s;
	ProtobufCMessage *m;
	ProtobufCError e;
	int before = requests_closed;

	assert(streaming__counter__sync_svc__unary(&other.base, &in, &err) == NULL);
	assert(err.code == PROTOBUF_C_ERROR_INVALID_ARGUMENT);
	protobuf_c_error_clear(&err);

	/* a stream of requests is closed even when the call is refused */
	s = streaming__counter__sync_svc__both(&other.base, requests_stream(1, 0));
	assert(protobuf_c_pull_stream_get_message(s, &m, &e) ==
	       PROTOBUF_C_PULL_ERROR && e.code == PROTOBUF_C_ERROR_INVALID_ARGUMENT);
	protobuf_c_pull_stream_close(s);
	assert(requests_closed == before + 1);

	/* a method index that is out of range; an input of the wrong type */
	data.method_index = 9;
	protobuf_c_sync_svc_invoke(svc, &streaming__counter__svc_descriptor, &data);
	assert(result.error.code == PROTOBUF_C_ERROR_INVALID_ARGUMENT);
	protobuf_c_sync_call_result_clear(svc, &result);
	{
		Streaming__Rsp wrong = STREAMING__RSP__INIT;

		data.method_index = 0;
		data.input = &wrong.base;
		protobuf_c_sync_svc_invoke(svc,
				&streaming__counter__svc_descriptor, &data);
		assert(result.error.code == PROTOBUF_C_ERROR_INVALID_ARGUMENT);
		protobuf_c_sync_call_result_clear(svc, &result);
	}
	/* a method the service does not implement */
	{
		Streaming__Counter_SyncSvc empty;

		streaming__counter__sync_svc_init(&empty, NULL);
		in.n = 1;
		assert(streaming__counter__sync_svc__unary(&empty.base, &in, &err) == NULL);
		assert(err.code == PROTOBUF_C_ERROR_UNIMPLEMENTED);
		protobuf_c_error_clear(&err);

		/* ... nor a method that takes a stream of requests: it is
		 * closed, and the answer is the same */
		before = requests_closed;
		assert(streaming__counter__sync_svc__up(&empty.base,
							requests_stream(1, 0),
							&err) == NULL);
		assert(err.code == PROTOBUF_C_ERROR_UNIMPLEMENTED);
		assert(requests_closed == before + 1);
		protobuf_c_error_clear(&err);
		before = requests_closed;
		s = streaming__counter__sync_svc__both(&empty.base,
						       requests_stream(1, 0));
		assert(protobuf_c_pull_stream_get_message(s, &m, &e) ==
		       PROTOBUF_C_PULL_ERROR &&
		       e.code == PROTOBUF_C_ERROR_UNIMPLEMENTED);
		protobuf_c_pull_stream_close(s);
		assert(requests_closed == before + 1);
	}
	/* no place for the outcome: nothing is called, nothing crashes */
	data.method_index = 0;
	data.input = (const ProtobufCMessage *) &in;
	data.result = NULL;
	protobuf_c_sync_svc_invoke(svc, &streaming__counter__svc_descriptor, &data);
}

static int destroyed;

static void
my_destroy(Streaming__Counter_SyncSvc *s)
{
	(void) s;
	destroyed++;
}

int
main(void)
{
	Streaming__Counter_SyncSvc svc = STREAMING__COUNTER__SYNC_SVC_INIT(my_);
	Streaming__Counter_SyncSvc init_svc;

	svc.base.free_message = my_free_message;
	svc.base.destroy = (void (*)(ProtobufCSyncSvc *)) my_destroy;
	test_unary(&svc.base);
	test_down(&svc.base);
	test_up(&svc.base);
	test_both(&svc.base);
	test_checks(&svc.base);
	assert(responses_live == 0);	/* everything was released */
	assert(frees_by_service > 0);	/* by the service's own hook */
	protobuf_c_sync_svc_destroy(&svc.base);
	assert(destroyed == 1);

	/* __sync_init sets the default hook: and nothing implemented */
	streaming__counter__sync_svc_init(&init_svc, NULL);
	assert(init_svc.base.free_message ==
	       protobuf_c_sync_svc_default_free_message);
	assert(init_svc.unary == NULL);
	{	/* and releases a response with protobuf_c_message_free_unpacked() */
		static const uint8_t packed[] = { 0x08, 0x05 };
		ProtobufCMessage *m = protobuf_c_message_unpack(
			&streaming__rsp__descriptor, NULL, sizeof packed, packed);
		ProtobufCSyncCallResult result = { { PROTOBUF_C_ERROR_OK, NULL }, m };

		assert(m != NULL);
		protobuf_c_sync_svc_free_message(&init_svc.base, NULL);
		protobuf_c_sync_call_result_clear(&init_svc.base, &result);
		assert(result.response == NULL);
	}

	printf("sync-service: ok (%d streams)\n", streams_closed);
	return 0;
}
