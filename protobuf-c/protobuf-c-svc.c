/*
 * Copyright (c) 2008-2025, Dave Benson and the protobuf-c authors.
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/* Services that stream: ProtobufCAsyncSvc, ProtobufCSyncSvc. */

#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include "protobuf-c-svc.h"

#define ASSERT_IS_MESSAGE_DESCRIPTOR(desc) \
	assert((desc)->magic == PROTOBUF_C__MESSAGE_DESCRIPTOR_MAGIC)

#define ASSERT_IS_SVC_DESCRIPTOR(desc) \
	assert((desc)->magic == PROTOBUF_C__SVC_DESCRIPTOR_MAGIC)

/* A generated service's virtual methods, as stored; and their real shapes. */
typedef void (*SvcGenericHandler)(void);
typedef void (*UnaryHandler)(void *service, const ProtobufCMessage *input,
			     ProtobufCAsyncSvcClosure closure, void *closure_data);
typedef void (*ServerStreamingHandler)(void *service,
				       const ProtobufCMessage *input,
				       ProtobufCPushStream *responses);
typedef void (*ClientStreamingHandler)(void *service,
				       ProtobufCPushStream *requests,
				       ProtobufCAsyncSvcClosure closure,
				       void *closure_data);
typedef void (*BidiHandler)(void *service, ProtobufCPushStream *requests,
			    ProtobufCPushStream *responses);

void
protobuf_c_async_svc_invoke_internal(ProtobufCAsyncSvc *service,
				   const ProtobufCAsyncInvokeData *data)
{
	const ProtobufCMethodDescriptor *method;
	SvcGenericHandler *handlers;
	SvcGenericHandler handler;
	unsigned flags;
	protobuf_c_boolean in, out;

	/*
	 * Verify that method_index is within range. If this fails, you are
	 * likely invoking a newly added method on an old service. (Although
	 * other memory corruption bugs can cause this assertion too.)
	 */
	assert(data->method_index < service->descriptor->service->n_methods);
	method = &service->descriptor->service->methods[data->method_index];
	flags = protobuf_c_svc_descriptor_method_flags(service->descriptor,
						       data->method_index);
	in = (flags & PROTOBUF_C_METHOD_INPUT_STREAMING) != 0;
	out = (flags & PROTOBUF_C_METHOD_OUTPUT_STREAMING) != 0;

	/* the arguments must suit the kind of method */
	assert(in ? data->requests != NULL &&
		    data->requests->descriptor == method->input
		  : data->input != NULL &&
		    data->input->descriptor == method->input);
	assert(out ? data->responses != NULL &&
		     data->responses->descriptor == method->output
		   : data->closure != NULL);

	/*
	 * Get the array of virtual methods (which are enumerated by the
	 * generated code).
	 */
	handlers = (SvcGenericHandler *) (service + 1);

	/*
	 * Get our method and invoke it.
	 * \todo Seems like handler == NULL is a situation that needs handling.
	 */
	handler = handlers[data->method_index];
	if (in && out)
		((BidiHandler) handler)(service, data->requests,
					data->responses);
	else if (in)
		((ClientStreamingHandler) handler)(service, data->requests,
						   data->closure,
						   data->closure_data);
	else if (out)
		((ServerStreamingHandler) handler)(service, data->input,
						   data->responses);
	else
		((UnaryHandler) handler)(service, data->input, data->closure,
					 data->closure_data);

	/*
	 * The method must have filled in its part of the requests. (The
	 * responses may be finished, and gone, by now.)
	 */
	assert(!in || (data->requests->message != NULL &&
		       data->requests->end != NULL &&
		       data->requests->error != NULL));
}

void
protobuf_c_async_svc_generated_init(ProtobufCAsyncSvc *service,
				  const ProtobufCSvcDescriptor *descriptor,
				  ProtobufCAsyncSvcDestroy destroy)
{
	ASSERT_IS_SVC_DESCRIPTOR(descriptor);
	service->descriptor = descriptor;
	service->destroy = destroy;
	service->invoke = protobuf_c_async_svc_invoke_internal;
	memset(service + 1, 0, descriptor->service->n_methods * sizeof(SvcGenericHandler));
}

void protobuf_c_async_svc_destroy(ProtobufCAsyncSvc *service)
{
	service->destroy(service);
}

unsigned
protobuf_c_svc_descriptor_method_flags(const ProtobufCSvcDescriptor *descriptor,
				       unsigned method_index)
{
	ASSERT_IS_SVC_DESCRIPTOR(descriptor);
	if (descriptor->method_flags == NULL ||
	    method_index >= descriptor->service->n_methods)
		return 0;
	return descriptor->method_flags[method_index];
}

/* === synchronous services === */

typedef ProtobufCMessage *(*SyncUnaryHandler)(void *service,
					      const ProtobufCMessage *input,
					      ProtobufCError *error);
typedef ProtobufCPullStream *(*SyncServerStreamingHandler)(
	void *service, const ProtobufCMessage *input);
typedef ProtobufCMessage *(*SyncClientStreamingHandler)(
	void *service, ProtobufCPullStream *requests, ProtobufCError *error);
typedef ProtobufCPullStream *(*SyncBidiHandler)(
	void *service, ProtobufCPullStream *requests);

static char *
sync_copy_text(const char *text)
{
	size_t len;
	char *copy;

	if (text == NULL)
		return NULL;
	len = strlen(text) + 1;
	copy = malloc(len);
	if (copy != NULL)
		memcpy(copy, text, len);
	return copy;
}

static void
sync_set_error(ProtobufCSyncCallResult *result, ProtobufCErrorCode code,
	       const char *text)
{
	protobuf_c_error_init(&result->error);
	result->error.code = code;
	result->error.message = sync_copy_text(text);
	if (result->error.message != NULL)
		result->error.flags |= PROTOBUF_C_ERROR_FLAG_MESSAGE_OWNED;
	result->response = NULL;
}

/* The error that a handler filled in becomes the result's: its details move,
 * and a message that it does not own is copied. */
static void
sync_take_error(ProtobufCSyncCallResult *result, ProtobufCError *error)
{
	if (error->message != NULL &&
	    !(error->flags & PROTOBUF_C_ERROR_FLAG_MESSAGE_OWNED)) {
		error->message = sync_copy_text(error->message);
		if (error->message != NULL)
			error->flags |= PROTOBUF_C_ERROR_FLAG_MESSAGE_OWNED;
	}
	result->error = *error;
	result->response = NULL;
	protobuf_c_error_init(error);
}

/* A stream of `descriptor` that fails at once. */
static ProtobufCPullStream *
sync_failed_stream(const ProtobufCMessageDescriptor *descriptor,
		   ProtobufCErrorCode code, const char *text)
{
	ProtobufCError error = PROTOBUF_C_ERROR_MAKE(code, text);

	return protobuf_c_pull_stream_alloc_failed(descriptor, NULL, &error);
}

void
protobuf_c_sync_svc_destroy(ProtobufCSyncSvc *service)
{
	service->destroy(service);
}

void
protobuf_c_sync_svc_invoke_internal(ProtobufCSyncSvc *service,
					const ProtobufCSyncInvokeData *data)
{
	const ProtobufCMethodDescriptor *method =
		&service->descriptor->service->methods[data->method_index];
	unsigned flags = protobuf_c_svc_descriptor_method_flags(
		service->descriptor, data->method_index);
	SvcGenericHandler handler =
		((SvcGenericHandler *) (service + 1))[data->method_index];
	protobuf_c_boolean in = (flags & PROTOBUF_C_METHOD_INPUT_STREAMING) != 0;
	protobuf_c_boolean out = (flags & PROTOBUF_C_METHOD_OUTPUT_STREAMING) != 0;
	ProtobufCError error = PROTOBUF_C_ERROR_INIT;

	/* protobuf_c_sync_svc_invoke() has checked the arguments */
	if (handler == NULL) {
		if (in)
			protobuf_c_pull_stream_close(data->requests);
		if (out)
			*data->responses = sync_failed_stream(method->output,
				PROTOBUF_C_ERROR_UNIMPLEMENTED,
				"method not implemented");
		else
			sync_set_error(data->result,
				       PROTOBUF_C_ERROR_UNIMPLEMENTED,
				       "method not implemented");
		return;
	}
	if (out) {
		ProtobufCPullStream *responses;

		if (in)
			responses = ((SyncBidiHandler) handler)(
				service, data->requests);
		else
			responses = ((SyncServerStreamingHandler) handler)(
				service, data->input);
		if (responses == NULL)
			responses = sync_failed_stream(method->output,
				PROTOBUF_C_ERROR_INTERNAL,
				"method returned no stream");
		*data->responses = responses;
	} else {
		ProtobufCMessage *response;

		if (in)
			response = ((SyncClientStreamingHandler) handler)(
				service, data->requests, &error);
		else
			response = ((SyncUnaryHandler) handler)(
				service, data->input, &error);
		if (response != NULL) {
			protobuf_c_error_init(&data->result->error);
			data->result->response = response;
			protobuf_c_error_clear(&error);
		} else if (error.code == PROTOBUF_C_ERROR_OK) {
			sync_set_error(data->result, PROTOBUF_C_ERROR_INTERNAL,
				       "method returned no response");
			protobuf_c_error_clear(&error);
		} else {
			sync_take_error(data->result, &error);
		}
	}
}

void
protobuf_c_sync_svc_generated_init(
	ProtobufCSyncSvc *service,
	const ProtobufCSvcDescriptor *descriptor,
	void (*destroy)(ProtobufCSyncSvc *))
{
	ASSERT_IS_SVC_DESCRIPTOR(descriptor);
	service->descriptor = descriptor;
	service->invoke = protobuf_c_sync_svc_invoke_internal;
	service->free_message = protobuf_c_sync_svc_default_free_message;
	service->destroy = destroy;
	memset(service + 1, 0, descriptor->service->n_methods * sizeof(SvcGenericHandler));
}

void
protobuf_c_sync_svc_invoke(ProtobufCSyncSvc *service,
			       const ProtobufCSvcDescriptor *expected,
			       const ProtobufCSyncInvokeData *data)
{
	const ProtobufCMethodDescriptor *method = NULL;
	protobuf_c_boolean in = 0, out = 0;
	const char *why = NULL;

	/* the kind of method is the one the caller means, whatever `service` is */
	if (data->method_index < expected->service->n_methods) {
		unsigned flags = protobuf_c_svc_descriptor_method_flags(
			expected, data->method_index);

		method = &expected->service->methods[data->method_index];
		in = (flags & PROTOBUF_C_METHOD_INPUT_STREAMING) != 0;
		out = (flags & PROTOBUF_C_METHOD_OUTPUT_STREAMING) != 0;
	}
	if (service->descriptor != expected)
		why = "not a service of the expected kind";
	else if (method == NULL)
		why = "no such method";
	else if (in ? data->requests == NULL ||
		      data->requests->descriptor != method->input
		    : data->input == NULL ||
		      data->input->descriptor != method->input)
		why = in ? "requests are not the method's input"
			 : "input is not the method's input";
	else if (out ? data->responses == NULL : data->result == NULL)
		why = "no place for the outcome";
	if (why != NULL) {
		/* what is closed and what is filled in depends on how far we got */
		if (data->requests != NULL)
			protobuf_c_pull_stream_close(data->requests);
		if (method != NULL && out && data->responses != NULL)
			*data->responses = sync_failed_stream(method->output,
				PROTOBUF_C_ERROR_INVALID_ARGUMENT, why);
		else if (data->result != NULL)
			sync_set_error(data->result,
				       PROTOBUF_C_ERROR_INVALID_ARGUMENT, why);
		return;
	}
	if (out)
		*data->responses = NULL;
	else {
		protobuf_c_error_init(&data->result->error);
		data->result->response = NULL;
	}
	service->invoke(service, data);
	if (out && *data->responses == NULL)
		*data->responses = sync_failed_stream(method->output,
			PROTOBUF_C_ERROR_INTERNAL, "service gave no stream");
}

void
protobuf_c_sync_svc_default_free_message(ProtobufCSyncSvc *service,
					     ProtobufCMessage *message)
{
	(void) service;
	protobuf_c_message_free_unpacked(message, NULL);
}

void
protobuf_c_sync_svc_free_message(ProtobufCSyncSvc *service,
				     void *message)
{
	ProtobufCMessage *m = message;

	if (m == NULL)
		return;
	ASSERT_IS_MESSAGE_DESCRIPTOR(m->descriptor);
	service->free_message(service, m);
}

void
protobuf_c_sync_call_result_clear(ProtobufCSyncSvc *service,
				  ProtobufCSyncCallResult *result)
{
	protobuf_c_error_clear(&result->error);
	protobuf_c_sync_svc_free_message(service, result->response);
	result->response = NULL;
}

ProtobufCMessage *
protobuf_c_sync_call_result_take(ProtobufCSyncCallResult *result,
				 ProtobufCError *error_out)
{
	ProtobufCMessage *response = result->response;

	if (error_out != NULL)
		*error_out = result->error;
	else
		protobuf_c_error_clear(&result->error);
	result->response = NULL;
	protobuf_c_error_init(&result->error);
	return response;
}

