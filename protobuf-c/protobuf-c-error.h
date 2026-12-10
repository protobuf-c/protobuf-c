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

#ifndef PROTOBUF_C_ERROR_H
#define PROTOBUF_C_ERROR_H

/**
 * \file
 * Errors of calls and streams: a code, a message, and details keyed by who
 * added them. The functions are in protobuf-c.h.
 */

/** Error codes: the same numbers as gRPC's status codes. */
typedef enum {
	PROTOBUF_C_ERROR_OK = 0,	/**< no error */
	PROTOBUF_C_ERROR_CANCELLED = 1,
	PROTOBUF_C_ERROR_UNKNOWN = 2,
	PROTOBUF_C_ERROR_INVALID_ARGUMENT = 3,
	PROTOBUF_C_ERROR_DEADLINE_EXCEEDED = 4,
	PROTOBUF_C_ERROR_NOT_FOUND = 5,
	PROTOBUF_C_ERROR_ALREADY_EXISTS = 6,
	PROTOBUF_C_ERROR_PERMISSION_DENIED = 7,
	PROTOBUF_C_ERROR_RESOURCE_EXHAUSTED = 8,
	PROTOBUF_C_ERROR_FAILED_PRECONDITION = 9,
	PROTOBUF_C_ERROR_ABORTED = 10,
	PROTOBUF_C_ERROR_OUT_OF_RANGE = 11,
	PROTOBUF_C_ERROR_UNIMPLEMENTED = 12,
	PROTOBUF_C_ERROR_INTERNAL = 13,
	PROTOBUF_C_ERROR_UNAVAILABLE = 14,
	PROTOBUF_C_ERROR_DATA_LOSS = 15,
	PROTOBUF_C_ERROR_UNAUTHENTICATED = 16
} ProtobufCErrorCode;

struct ProtobufCBuffer;

/**
 * Names a kind of detail of an error, and knows what to do with its data. A
 * key is told apart by its address, and is usually a `static const` object.
 */
typedef struct ProtobufCErrorDetailKey ProtobufCErrorDetailKey;
struct ProtobufCErrorDetailKey {
	const char *name;		/**< for debugging */
	/** Release the data of a detail. `key` is this key, so that one function
	 * can serve several. May be NULL. */
	void (*destroy)(const ProtobufCErrorDetailKey *key, void *data);
	/** Append a description of the data to `out`, for debugging. `key` is
	 * this key, so that one function can serve several. May be NULL. */
	void (*to_string)(const ProtobufCErrorDetailKey *key, const void *data,
			  struct ProtobufCBuffer *out);
	unsigned flags;			/**< none defined: 0 */
	void *reserved;			/**< NULL */
};

/** One detail of an error. See protobuf_c_error_add_detail(). */
typedef struct ProtobufCErrorDetail ProtobufCErrorDetail;
struct ProtobufCErrorDetail {
	const ProtobufCErrorDetailKey *key;
	void *data;
	ProtobufCErrorDetail *next;
	unsigned flags;			/**< none defined: 0 */
	void *reserved;			/**< NULL */
};

/** Bits of the `flags` of a ProtobufCError. */
typedef enum {
	/** `message` was allocated with malloc(), and belongs to the error. */
	PROTOBUF_C_ERROR_FLAG_MESSAGE_OWNED = (1 << 0)
} ProtobufCErrorFlag;

/**
 * Why something failed.
 *
 * An error that is yours (you initialized it, or were given it to keep) is
 * released with protobuf_c_error_clear(). One that is passed to you as
 * `const` is only valid during the call, and is not yours to clear. Do not
 * keep a copy made with `=`: it would share the message and details.
 */
typedef struct {
	ProtobufCErrorCode code;
	const char *message;		/**< may be NULL */
	ProtobufCErrorDetail *details;	/**< newest first */
	unsigned flags;			/**< ::ProtobufCErrorFlag */
	void *reserved;			/**< NULL */
} ProtobufCError;

/** An error that holds nothing. */
#define PROTOBUF_C_ERROR_INIT \
	{ PROTOBUF_C_ERROR_OK, NULL, NULL, 0, NULL }

/** An error with a code and a message that it does not own. */
#define PROTOBUF_C_ERROR_MAKE(code, message) \
	{ (code), (message), NULL, 0, NULL }

#endif /* PROTOBUF_C_ERROR_H */
