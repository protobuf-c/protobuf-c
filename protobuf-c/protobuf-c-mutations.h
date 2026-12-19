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

/*
 * What the headers made with the generator option `setters` call; see SETTERS.md. For the generated code:
 * programs use the typed functions there, and protobuf_c_message_copy() and _merge() (protobuf-c.h).
 * A NULL allocator is malloc(), realloc() and free().
 */

#ifndef PROTOBUF_C_MUTATIONS_H
#define PROTOBUF_C_MUTATIONS_H

#include "protobuf-c.h"

PROTOBUF_C__BEGIN_DECLS

PROTOBUF_C__API
void *protobuf_c_setters_alloc(ProtobufCAllocator *allocator, size_t size);

PROTOBUF_C__API
void protobuf_c_setters_free(ProtobufCAllocator *allocator, const void *data);

PROTOBUF_C__API
void *protobuf_c_setters_dup(ProtobufCAllocator *allocator, const void *data, size_t len);

PROTOBUF_C__API
char *protobuf_c_setters_strdup(ProtobufCAllocator *allocator, const char *str);

/* free a string or bytes unless it is the field's default, `def`, which is static */
PROTOBUF_C__API
void protobuf_c_setters_free_string(ProtobufCAllocator *allocator, const char *str, const void *def);

PROTOBUF_C__API
void protobuf_c_setters_free_bytes(ProtobufCAllocator *allocator, const ProtobufCBinaryData *bytes, const void *def);

PROTOBUF_C__API
void protobuf_c_setters_free_message(ProtobufCAllocator *allocator, void *message);

/* a new, initialized message */
PROTOBUF_C__API
void *protobuf_c_setters_new(ProtobufCAllocator *allocator, const ProtobufCMessageDescriptor *descriptor);

/* Append `n` new messages to a repeated field, given the addresses of its array and count. If FALSE, the field
 * has the elements it had (its array may have moved). */
PROTOBUF_C__API
protobuf_c_boolean protobuf_c_setters_append_new_n(ProtobufCAllocator *allocator, void *array_member,
						   size_t *n_member, size_t n,
						   const ProtobufCMessageDescriptor *descriptor);

/* Make an array of `n` elements hold `n + more`. NULL if there is no memory, and then it is as it was. */
PROTOBUF_C__API
void *protobuf_c_setters_grow(ProtobufCAllocator *allocator, void *array, size_t n, size_t more, size_t size);

PROTOBUF_C__END_DECLS

#endif  /* PROTOBUF_C_MUTATIONS_H */
