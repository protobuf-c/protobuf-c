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
 * Errors of calls and streams: a code and a message.
 */

/** Error codes: the same numbers as gRPC's status codes. */
typedef enum {
	PROTOBUF_C_ERROR_OK = 0,	/**< never in a ProtobufCError */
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

/** Why something failed. Valid only during the call it is passed to. */
typedef struct {
	ProtobufCErrorCode code;
	const char *message;		/**< may be NULL */
} ProtobufCError;

#endif /* PROTOBUF_C_ERROR_H */
