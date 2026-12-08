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

#ifndef PROTOBUF_C_SECURE_BUFFER_H
#define PROTOBUF_C_SECURE_BUFFER_H

/**
 * \file
 * A ProtobufCBuffer that zeroes its memory: ProtobufCSecureBuffer.
 */

#include <protobuf-c/protobuf-c.h>

PROTOBUF_C__BEGIN_DECLS

/**
 * A ProtobufCBuffer for output that must not be left behind: it grows like a
 * ProtobufCBufferSimple, but zeroes every block it gives up (the old one when
 * it grows, and all of it in protobuf_c_secure_buffer_clear()), in a way the
 * compiler cannot optimize away. The data are `data[0..len)`. If memory runs
 * out, appending stops and `failed` is set: check it before using the data.
 */
typedef struct ProtobufCSecureBuffer {
	/** "Base class": pass `&buffer.base` or a cast to ProtobufCBuffer. */
	ProtobufCBuffer base;
	size_t len, alloced;
	uint8_t *data;
	protobuf_c_boolean failed;
	/** NULL means malloc and free. */
	ProtobufCAllocator *allocator;
} ProtobufCSecureBuffer;

/** Make an empty buffer. `allocator` may be NULL. */
PROTOBUF_C__API
void
protobuf_c_secure_buffer_init(ProtobufCSecureBuffer *buffer,
			      ProtobufCAllocator *allocator);

/** Zero and free the memory of the buffer; it is empty again. */
PROTOBUF_C__API
void
protobuf_c_secure_buffer_clear(ProtobufCSecureBuffer *buffer);

PROTOBUF_C__END_DECLS

#endif /* PROTOBUF_C_SECURE_BUFFER_H */
