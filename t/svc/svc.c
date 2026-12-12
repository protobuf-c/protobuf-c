/* The types of protobuf-c-svc.h: a service of each kind, called through its
 * function pointers, and a service descriptor with streaming flags. (The
 * functions that create and call services are not part of protobuf-c.) */
#include <assert.h>
#include <stdio.h>

#include <protobuf-c/protobuf-c-svc.h>

static const ProtobufCMethodDescriptor methods[] = {
	{ "Plain", NULL, NULL },
	{ "Upload", NULL, NULL },
};
static const ProtobufCServiceDescriptor service = {
	PROTOBUF_C__SERVICE_DESCRIPTOR_MAGIC,
	"t.Svc", "Svc", "Svc", "t", 2, methods, NULL
};
static const unsigned flags[] = { 0, PROTOBUF_C_METHOD_INPUT_STREAMING };
static const ProtobufCSvcDescriptor svc_descriptor = {
	PROTOBUF_C__SVC_DESCRIPTOR_MAGIC, sizeof(ProtobufCSvcDescriptor),
	&service, flags
};

static int async_calls, sync_calls, destroyed;

static void
async_invoke(ProtobufCAsyncSvc *s, const ProtobufCAsyncInvokeData *data)
{
	(void) s;
	assert(data->struct_size == sizeof(ProtobufCAsyncInvokeData));
	async_calls += (int) data->method_index + 1;
}
static void async_destroy(ProtobufCAsyncSvc *s) { (void) s; destroyed++; }

static void
sync_invoke(ProtobufCSyncSvc *s, const ProtobufCSyncInvokeData *data)
{
	(void) s;
	sync_calls += (int) data->method_index + 1;
}
static void sync_free(ProtobufCSyncSvc *s, ProtobufCMessage *m) { (void) s; (void) m; }
static void sync_destroy(ProtobufCSyncSvc *s) { (void) s; destroyed++; }

int
main(void)
{
	ProtobufCAsyncSvc a = { &svc_descriptor, async_invoke, async_destroy };
	ProtobufCSyncSvc s = { &svc_descriptor, sync_invoke, sync_free, sync_destroy };
	ProtobufCAsyncInvokeData ad = { sizeof ad, 1, NULL, NULL, NULL, NULL, NULL };
	ProtobufCSyncInvokeData sd = { sizeof sd, 0, NULL, NULL, NULL, NULL };

	assert(svc_descriptor.service->n_methods == 2);
	assert(!(svc_descriptor.method_flags[0] & PROTOBUF_C_METHOD_INPUT_STREAMING));
	assert(svc_descriptor.method_flags[1] & PROTOBUF_C_METHOD_INPUT_STREAMING);
	assert(!(svc_descriptor.method_flags[1] & PROTOBUF_C_METHOD_OUTPUT_STREAMING));

	a.invoke(&a, &ad);
	s.invoke(&s, &sd);
	assert(async_calls == 2 && sync_calls == 1);
	a.destroy(&a);
	s.destroy(&s);
	assert(destroyed == 2);
	puts("svc: ok");
	return 0;
}
