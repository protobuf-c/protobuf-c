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

#include <stdlib.h>
#include <string.h>

#include "protobuf-c-secure-buffer.h"

/* Zero memory so that the compiler cannot drop the stores. */
static void
wipe(void *p, size_t n)
{
	volatile unsigned char *v = p;

	while (n-- > 0)
		*v++ = 0;
#if defined(__GNUC__)
	__asm__ __volatile__("" : : "r"(p) : "memory");
#endif
}

static void *
sys_alloc(void *data, size_t size)
{
	(void) data;
	return malloc(size);
}

static void
sys_free(void *data, void *p)
{
	(void) data;
	free(p);
}

static ProtobufCAllocator sys_allocator = { sys_alloc, sys_free, NULL };

static void
secure_append(ProtobufCBuffer *base, size_t len, const uint8_t *data)
{
	ProtobufCSecureBuffer *b = (ProtobufCSecureBuffer *) base;
	ProtobufCAllocator *a = b->allocator != NULL ? b->allocator : &sys_allocator;

	if (b->failed || len == 0)
		return;
	if (b->len + len > b->alloced) {
		size_t cap = b->alloced != 0 ? b->alloced : 256;
		uint8_t *nd;

		while (cap < b->len + len)
			cap *= 2;
		nd = a->alloc(a->allocator_data, cap);
		if (nd == NULL) {
			b->failed = 1;
			return;
		}
		if (b->len > 0)
			memcpy(nd, b->data, b->len);
		if (b->data != NULL) {
			wipe(b->data, b->alloced);
			a->free(a->allocator_data, b->data);
		}
		b->data = nd;
		b->alloced = cap;
	}
	memcpy(b->data + b->len, data, len);
	b->len += len;
}

void
protobuf_c_secure_buffer_init(ProtobufCSecureBuffer *b, ProtobufCAllocator *allocator)
{
	memset(b, 0, sizeof *b);
	b->base.append = secure_append;
	b->allocator = allocator;
}

void
protobuf_c_secure_buffer_clear(ProtobufCSecureBuffer *b)
{
	ProtobufCAllocator *a = b->allocator != NULL ? b->allocator : &sys_allocator;

	if (b->data != NULL) {
		wipe(b->data, b->alloced);
		a->free(a->allocator_data, b->data);
	}
	b->data = NULL;
	b->len = b->alloced = 0;
	b->failed = 0;
}
