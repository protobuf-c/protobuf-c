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
 * Streams of messages: ProtobufCPushStream, used by streaming service methods,
 * and ProtobufCPullStream. protobuf-c.h declares both as opaque types.
 */

#ifndef PROTOBUF_C_STREAMS_H
#define PROTOBUF_C_STREAMS_H

#include "protobuf-c.h"

PROTOBUF_C__BEGIN_DECLS

/**
 * A sequence of messages pushed by a producer to a consumer: the object that joins
 * the two. Get one from protobuf_c_push_stream_alloc(); either side, or a third
 * party, may do that. Then the consumer fills in its part and the producer its own.
 *
 * The producer passes any number of messages with
 * protobuf_c_push_stream_message(), then finishes with exactly one of
 * protobuf_c_push_stream_end() or protobuf_c_push_stream_error(). Only the
 * producer finishes a stream. Finishing calls the consumer's end() or error(), then
 * `consumer_destroy`, then `producer_destroy`, and frees the stream: neither side
 * may use it afterwards.
 *
 * For a stream passed to a service method, each side must fill in its part
 * before handing over: the caller before the call, the method before it
 * returns. Nothing is written to a stream of requests until the method has
 * returned.
 *
 * Streams are for one thread, unless whoever provides one says otherwise.
 *
 * (Nothing to do with HTTP/2's "server push": the name says that the producer
 * hands each message to the consumer. In a ProtobufCPullStream, the consumer asks
 * for it.)
 */
struct ProtobufCPushStream {
	/* set by protobuf_c_push_stream_alloc() */

	/** What message() takes. */
	const ProtobufCMessageDescriptor *descriptor;
	/** What the stream was allocated with, and is freed with. */
	ProtobufCAllocator *allocator;

	/*
	 * The consumer's part. message(), end() and error() are required (see
	 * protobuf_c_push_stream_discard()).
	 */

	/** `message` is of type `descriptor`, and valid only during the call. */
	void (*message)(ProtobufCPushStream *stream,
			const ProtobufCMessage *message);
	/** Everything has been written. */
	void (*end)(ProtobufCPushStream *stream);
	/**
	 * The writing failed or was cancelled: what has arrived may be only a
	 * part.
	 */
	void (*error)(ProtobufCPushStream *stream, const ProtobufCError *error);
	/** The consumer's, for its methods. */
	void *consumer_data;
	/** Called once, after end() or error(); may be NULL. */
	void (*consumer_destroy)(ProtobufCPushStream *stream);

	/*
	 * The producer's part: all optional. It is how the consumer reaches the
	 * producer.
	 */

	/**
	 * Advice to stop (or resume) writing. Messages may still arrive after a
	 * pause. A stream starts unpaused; saying the same again does nothing.
	 * May be called from inside message(). Resuming must not lead to
	 * message() before pause() returns, and pause() must not finish the
	 * stream.
	 */
	void (*pause)(ProtobufCPushStream *stream, protobuf_c_boolean is_paused);
	/**
	 * The consumer wants no more. The producer is to finish the stream with
	 * PROTOBUF_C_ERROR_CANCELLED, but not from inside this call, nor while a
	 * message() is in progress; until then the stream stays valid, and the
	 * consumer ignores what arrives. A producer without this method carries on
	 * to its own end.
	 */
	void (*cancel)(ProtobufCPushStream *stream);
	/** The producer's, for its methods. */
	void *producer_data;
	/** Called once, after `consumer_destroy`; may be NULL. */
	void (*producer_destroy)(ProtobufCPushStream *stream);
};

/** What ProtobufCPullStream::get_message() found. */
typedef enum {
	/** A message. */
	PROTOBUF_C_PULL_MESSAGE,
	/** Nothing yet: wait for ready(). */
	PROTOBUF_C_PULL_BLOCKED,
	/** Everything has been delivered. */
	PROTOBUF_C_PULL_END,
	/** It failed: what has been delivered may be only a part. */
	PROTOBUF_C_PULL_ERROR
} ProtobufCPullResult;

/**
 * A sequence of messages which a consumer asks a producer for, one at a time. Get
 * one from protobuf_c_pull_stream_alloc(); either side, or a third party, may
 * do that. Then the producer fills in its part and the consumer its own, before the
 * first protobuf_c_pull_stream_get_message().
 *
 * The *consumer* finishes the stream, with protobuf_c_pull_stream_close(), which
 * calls `consumer_destroy`, then `producer_destroy`, and frees the stream. Closing
 * it before PROTOBUF_C_PULL_END or PROTOBUF_C_PULL_ERROR is how a consumer
 * cancels: the producer learns of it from `producer_destroy`, after which it must
 * not use the stream.
 *
 * There is no flow control: a producer that finds messages piling up, because the
 * consumer is not asking for them, has to slow its own source.
 *
 * Generated services use ProtobufCPushStream, not this, except for
 * synchronous services (ProtobufCSyncService). Streams are for one
 * thread, unless whoever provides one says otherwise.
 */
struct ProtobufCPullStream {
	/* set by protobuf_c_pull_stream_alloc() */

	/** The type of the messages. */
	const ProtobufCMessageDescriptor *descriptor;
	/** What the stream was allocated with, and is freed with. */
	ProtobufCAllocator *allocator;

	/* The producer's part: the two methods are required. */

	/**
	 * Take the next message. For PROTOBUF_C_PULL_MESSAGE, set
	 * `*message_out`, which stays valid until given to free_message(). For
	 * PROTOBUF_C_PULL_ERROR, set `*error_out`. Its message and details
	 * remain the stream's: they stay valid until the stream is closed, which
	 * releases them, and the consumer does not clear the error. Not to be
	 * called again after END or ERROR.
	 */
	ProtobufCPullResult (*get_message)(ProtobufCPullStream *stream,
					   ProtobufCMessage **message_out,
					   ProtobufCError *error_out);
	/**
	 * Release a message from get_message(). A consumer may hold several, in
	 * any order, but must release them all before closing the stream.
	 */
	void (*free_message)(ProtobufCPullStream *stream,
			     ProtobufCMessage *message);
	/** The producer's, for its methods. */
	void *producer_data;
	/** Called once, from protobuf_c_pull_stream_close(); may be NULL. */
	void (*producer_destroy)(ProtobufCPullStream *stream);

	/* The consumer's part. */

	/**
	 * Called once after get_message() has returned BLOCKED, when it has
	 * something else to say; never from inside get_message(). The consumer
	 * may get messages, or close the stream, from inside it, so the producer
	 * must not use the stream afterwards without knowing that it is still
	 * there. May be NULL only if the producer is known never to block.
	 */
	void (*ready)(ProtobufCPullStream *stream);
	/** The consumer's, for its methods. */
	void *consumer_data;
	/** Called once, from protobuf_c_pull_stream_close(); may be NULL. */
	void (*consumer_destroy)(ProtobufCPullStream *stream);
};

/**
 * A new stream of `descriptor`'s messages, with every other member NULL.
 * `allocator` may be NULL for malloc() and free(); otherwise it must outlive the
 * stream. Returns NULL if there is no memory.
 */
PROTOBUF_C__API
ProtobufCPushStream *
protobuf_c_push_stream_alloc(const ProtobufCMessageDescriptor *descriptor,
			     ProtobufCAllocator *allocator);

/**
 * Free a stream's memory, calling nothing. Finishing a stream does this, so
 * this is only for one that never came to be used.
 */
PROTOBUF_C__API
void
protobuf_c_push_stream_free(ProtobufCPushStream *stream);

/**
 * Fill in the consumer's methods with ones that ignore everything: for a method
 * that has failed and wants none of its requests.
 */
PROTOBUF_C__API
void
protobuf_c_push_stream_discard(ProtobufCPushStream *stream);

/**
 * Give a stream its next message. Returns false, delivering nothing, if
 * `message` is not of the stream's type.
 */
PROTOBUF_C__API
protobuf_c_boolean
protobuf_c_push_stream_message(ProtobufCPushStream *stream,
			       const ProtobufCMessage *message);

/** Finish a stream: all has been written. The stream is freed. */
PROTOBUF_C__API
void
protobuf_c_push_stream_end(ProtobufCPushStream *stream);

/** Finish a stream that failed, or is cancelled by its producer. */
PROTOBUF_C__API
void
protobuf_c_push_stream_error(ProtobufCPushStream *stream,
			     const ProtobufCError *error);

/** Call the stream's pause(), if it has one. */
PROTOBUF_C__API
void
protobuf_c_push_stream_pause(ProtobufCPushStream *stream,
			     protobuf_c_boolean is_paused);

/** Call the stream's cancel(), if it has one. */
PROTOBUF_C__API
void
protobuf_c_push_stream_cancel(ProtobufCPushStream *stream);

/** Like protobuf_c_push_stream_alloc(). */
PROTOBUF_C__API
ProtobufCPullStream *
protobuf_c_pull_stream_alloc(const ProtobufCMessageDescriptor *descriptor,
			     ProtobufCAllocator *allocator);

/**
 * Free a stream's memory, calling nothing: only for one that never came to be
 * used. Otherwise, close it.
 */
PROTOBUF_C__API
void
protobuf_c_pull_stream_free(ProtobufCPullStream *stream);

/**
 * Call the stream's get_message(). `*message_out` is NULL unless the result is
 * PROTOBUF_C_PULL_MESSAGE, and `*error_out` is cleared unless it is
 * PROTOBUF_C_PULL_ERROR.
 */
PROTOBUF_C__API
ProtobufCPullResult
protobuf_c_pull_stream_get_message(ProtobufCPullStream *stream,
				   ProtobufCMessage **message_out,
				   ProtobufCError *error_out);

/** Release a message got from the stream. */
PROTOBUF_C__API
void
protobuf_c_pull_stream_free_message(ProtobufCPullStream *stream,
				    ProtobufCMessage *message);

/**
 * A stream that has failed already: its first protobuf_c_pull_stream_get_message()
 * says PROTOBUF_C_PULL_ERROR with the code and a copy of the message of `error`
 * (not its details). For a producer that cannot start. Returns NULL if there is no memory.
 */
PROTOBUF_C__API
ProtobufCPullStream *
protobuf_c_pull_stream_alloc_failed(const ProtobufCMessageDescriptor *descriptor,
				    ProtobufCAllocator *allocator,
				    const ProtobufCError *error);

/** For the producer: call the stream's ready(), if it has one. */
PROTOBUF_C__API
void
protobuf_c_pull_stream_ready(ProtobufCPullStream *stream);

/** For the consumer: finish with the stream, which is freed. */
PROTOBUF_C__API
void
protobuf_c_pull_stream_close(ProtobufCPullStream *stream);

PROTOBUF_C__END_DECLS

#endif /* PROTOBUF_C_STREAMS_H */
