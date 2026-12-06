/*
 * Copyright (c) 2026, The protobuf-c authors.
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *
 *     * Redistributions of source code must retain the above copyright
 *       notice, this list of conditions and the following disclaimer.
 *
 *     * Redistributions in binary form must reproduce the above copyright
 *       notice, this list of conditions and the following disclaimer in the
 *       documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
 * LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * Between the registry and the .proto parser (not installed).
 */

#ifndef PROTOBUF_C_REGISTRY_INTERNAL_H
#define PROTOBUF_C_REGISTRY_INTERNAL_H

#include "protobuf-c-registry.h"

/* The allocator of the registry (never NULL). */
ProtobufCAllocator *
protobuf_c_registry__allocator(const ProtobufCRegistry *registry);

/*
 * Make the registry keep `data` until it is freed, when `destroy(data)` is
 * called (after everything else is freed, and in the opposite order of
 * adoption). Returns false on out of memory, in which case the caller still
 * owns `data`.
 */
protobuf_c_boolean
protobuf_c_registry__adopt(ProtobufCRegistry *registry, void *data,
			   void (*destroy)(void *data));

#endif /* PROTOBUF_C_REGISTRY_INTERNAL_H */
