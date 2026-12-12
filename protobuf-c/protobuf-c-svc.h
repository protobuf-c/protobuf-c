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

#ifndef PROTOBUF_C_SVC_H
#define PROTOBUF_C_SVC_H

/**
 * \file
 * The descriptor of a service that can stream: ProtobufCSvcDescriptor, which
 * says which methods do. (ProtobufCService, in protobuf-c.h, is as it was in
 * protobuf-c 1.x.)
 */

#include <protobuf-c/protobuf-c.h>

PROTOBUF_C__BEGIN_DECLS

typedef struct ProtobufCSvcDescriptor ProtobufCSvcDescriptor;

/** Bits of the flags of a method (see ProtobufCSvcDescriptor): the client sends a stream. */
#define PROTOBUF_C_METHOD_INPUT_STREAMING	(1u << 0)
/** The server sends a stream. */
#define PROTOBUF_C_METHOD_OUTPUT_STREAMING	(1u << 1)

/**
 * Magic value of a ProtobufCSvcDescriptor. */
#define PROTOBUF_C__SVC_DESCRIPTOR_MAGIC	0x2a4a8c1d

/**
 * What a service that can stream knows about itself that a
 * ProtobufCServiceDescriptor (which is as it was in protobuf-c 1.x) does not:
 * which methods stream. It points to the ProtobufCServiceDescriptor. The
 * services that use it, the streams, the errors and the code generator for
 * them are in protobuf-c-grpc2.
 *
 * The structure only grows at the end: read a member only if `struct_size`
 * covers it.
 */
struct ProtobufCSvcDescriptor {
	/** PROTOBUF_C__SVC_DESCRIPTOR_MAGIC */
	uint32_t			magic;
	/** sizeof(ProtobufCSvcDescriptor) in the code that made it. */
	size_t				struct_size;
	/** The service; its methods are those of this descriptor. */
	const ProtobufCServiceDescriptor *service;
	/**
	 * `service->n_methods` values of bitwise ORs of
	 * `PROTOBUF_C_METHOD_*_STREAMING`; NULL if no method streams.
	 */
	const unsigned			*method_flags;
};

PROTOBUF_C__END_DECLS

#endif /* PROTOBUF_C_SVC_H */
