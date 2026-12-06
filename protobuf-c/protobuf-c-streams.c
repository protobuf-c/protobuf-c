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

/*! \file
 * Streams of messages: see protobuf-c-streams.h.
 */

#include <assert.h>
#include <stdlib.h>	/* for malloc, free */
#include <string.h>	/* for memset */

#include "protobuf-c-streams.h"

static void *
default_alloc(void *allocator_data, size_t size)
{
	(void) allocator_data;
	return malloc(size);
}

static void
default_free(void *allocator_data, void *data)
{
	(void) allocator_data;
	free(data);
}

static ProtobufCAllocator default_allocator = {
	.alloc = &default_alloc,
	.free = &default_free,
	.allocator_data = NULL,
};

/* === push streams === */

ProtobufCPushStream *
protobuf_c_push_stream_alloc(const ProtobufCMessageDescriptor *descriptor,
			     ProtobufCAllocator *allocator)
{
	ProtobufCPushStream *stream;

	if (allocator == NULL)
		allocator = &default_allocator;
	stream = allocator->alloc(allocator->allocator_data, sizeof(*stream));
	if (stream == NULL)
		return NULL;
	memset(stream, 0, sizeof(*stream));
	stream->descriptor = descriptor;
	stream->allocator = allocator;
	return stream;
}

void
protobuf_c_push_stream_free(ProtobufCPushStream *stream)
{
	stream->allocator->free(stream->allocator->allocator_data, stream);
}

static void
discard_message(ProtobufCPushStream *stream, const ProtobufCMessage *message)
{
	(void) stream;
	(void) message;
}

static void
discard_end(ProtobufCPushStream *stream)
{
	(void) stream;
}

static void
discard_error(ProtobufCPushStream *stream, const ProtobufCError *error)
{
	(void) stream;
	(void) error;
}

void
protobuf_c_push_stream_discard(ProtobufCPushStream *stream)
{
	stream->message = discard_message;
	stream->end = discard_end;
	stream->error = discard_error;
}

protobuf_c_boolean
protobuf_c_push_stream_message(ProtobufCPushStream *stream,
			       const ProtobufCMessage *message)
{
	if (message == NULL || message->descriptor != stream->descriptor)
		return 0;
	stream->message(stream, message);
	return 1;
}

static void
finish_push_stream(ProtobufCPushStream *stream)
{
	if (stream->consumer_destroy != NULL)
		stream->consumer_destroy(stream);
	if (stream->producer_destroy != NULL)
		stream->producer_destroy(stream);
	protobuf_c_push_stream_free(stream);
}

void
protobuf_c_push_stream_end(ProtobufCPushStream *stream)
{
	stream->end(stream);
	finish_push_stream(stream);
}

void
protobuf_c_push_stream_error(ProtobufCPushStream *stream,
			     const ProtobufCError *error)
{
	stream->error(stream, error);
	finish_push_stream(stream);
}

void
protobuf_c_push_stream_pause(ProtobufCPushStream *stream,
			     protobuf_c_boolean is_paused)
{
	if (stream->pause != NULL)
		stream->pause(stream, is_paused);
}

void
protobuf_c_push_stream_cancel(ProtobufCPushStream *stream)
{
	if (stream->cancel != NULL)
		stream->cancel(stream);
}

/* === pull streams === */

ProtobufCPullStream *
protobuf_c_pull_stream_alloc(const ProtobufCMessageDescriptor *descriptor,
			     ProtobufCAllocator *allocator)
{
	ProtobufCPullStream *stream;

	if (allocator == NULL)
		allocator = &default_allocator;
	stream = allocator->alloc(allocator->allocator_data, sizeof(*stream));
	if (stream == NULL)
		return NULL;
	memset(stream, 0, sizeof(*stream));
	stream->descriptor = descriptor;
	stream->allocator = allocator;
	return stream;
}

/* a stream's producer_data when it has failed already */
typedef struct {
	ProtobufCErrorCode code;
	char *text;			/* NULL, or follows this struct */
} FailedStream;

static ProtobufCPullResult
failed_get_message(ProtobufCPullStream *stream, ProtobufCMessage **message_out,
		   ProtobufCError *error_out)
{
	const FailedStream *f = stream->producer_data;

	(void) message_out;
	error_out->code = f->code;
	error_out->message = f->text;
	return PROTOBUF_C_PULL_ERROR;
}

static void
failed_free_message(ProtobufCPullStream *stream, ProtobufCMessage *message)
{
	(void) stream;
	(void) message;
}

static void
failed_destroy(ProtobufCPullStream *stream)
{
	stream->allocator->free(stream->allocator->allocator_data,
				stream->producer_data);
}

ProtobufCPullStream *
protobuf_c_pull_stream_alloc_failed(const ProtobufCMessageDescriptor *descriptor,
				    ProtobufCAllocator *allocator,
				    const ProtobufCError *error)
{
	ProtobufCPullStream *stream =
		protobuf_c_pull_stream_alloc(descriptor, allocator);
	size_t len = error->message != NULL ? strlen(error->message) + 1 : 0;
	FailedStream *f;

	if (stream == NULL)
		return NULL;
	f = stream->allocator->alloc(stream->allocator->allocator_data,
				     sizeof(*f) + len);
	if (f == NULL) {
		protobuf_c_pull_stream_free(stream);
		return NULL;
	}
	f->code = error->code;
	f->text = NULL;
	if (len > 0) {
		f->text = (char *) (f + 1);
		memcpy(f->text, error->message, len);
	}
	stream->producer_data = f;
	stream->get_message = failed_get_message;
	stream->free_message = failed_free_message;
	stream->producer_destroy = failed_destroy;
	return stream;
}

void
protobuf_c_pull_stream_free(ProtobufCPullStream *stream)
{
	stream->allocator->free(stream->allocator->allocator_data, stream);
}

ProtobufCPullResult
protobuf_c_pull_stream_get_message(ProtobufCPullStream *stream,
				   ProtobufCMessage **message_out,
				   ProtobufCError *error_out)
{
	ProtobufCPullResult result;

	*message_out = NULL;
	error_out->code = PROTOBUF_C_ERROR_OK;
	error_out->message = NULL;
	result = stream->get_message(stream, message_out, error_out);
	assert(result != PROTOBUF_C_PULL_MESSAGE ||
	       (*message_out != NULL &&
		(*message_out)->descriptor == stream->descriptor));
	return result;
}

void
protobuf_c_pull_stream_free_message(ProtobufCPullStream *stream,
				    ProtobufCMessage *message)
{
	stream->free_message(stream, message);
}

void
protobuf_c_pull_stream_ready(ProtobufCPullStream *stream)
{
	if (stream->ready != NULL)
		stream->ready(stream);
}

void
protobuf_c_pull_stream_close(ProtobufCPullStream *stream)
{
	if (stream->consumer_destroy != NULL)
		stream->consumer_destroy(stream);
	if (stream->producer_destroy != NULL)
		stream->producer_destroy(stream);
	protobuf_c_pull_stream_free(stream);
}
