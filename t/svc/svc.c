/* The type of protobuf-c-svc.h: a service descriptor with streaming flags. */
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

int
main(void)
{
	assert(svc_descriptor.struct_size == sizeof(ProtobufCSvcDescriptor));
	assert(svc_descriptor.service->n_methods == 2);
	assert(!(svc_descriptor.method_flags[0] & PROTOBUF_C_METHOD_INPUT_STREAMING));
	assert(svc_descriptor.method_flags[1] & PROTOBUF_C_METHOD_INPUT_STREAMING);
	assert(!(svc_descriptor.method_flags[1] & PROTOBUF_C_METHOD_OUTPUT_STREAMING));
	puts("svc: ok");
	return 0;
}
