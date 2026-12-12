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
 * The types of services that can stream, and report errors. (ProtobufCService,
 * in protobuf-c.h, is as it was in protobuf-c 1.x.)
 *
 * This file only defines the types, which a library that provides or calls
 * such services shares with others (protobuf-c-grpc2 is one). The streams,
 * the errors, the functions that create and call these services, and the
 * code generator for them are not part of protobuf-c; they are opaque or
 * incomplete types here.
 *
 * This file has three parts:
 *
 *  1. What the two kinds of service share: ProtobufCSvcDescriptor.
 *  2. ProtobufCAsyncSvc: methods take callbacks.
 *  3. ProtobufCSyncSvc: methods wait for the answer.
 */

#include <protobuf-c/protobuf-c.h>

PROTOBUF_C__BEGIN_DECLS

/* Types that the library providing the services defines. */
typedef struct ProtobufCError ProtobufCError;
typedef struct ProtobufCPushStream ProtobufCPushStream;
typedef struct ProtobufCPullStream ProtobufCPullStream;
typedef struct ProtobufCSyncCallResult ProtobufCSyncCallResult;

typedef struct ProtobufCSvcDescriptor ProtobufCSvcDescriptor;
typedef struct ProtobufCAsyncSvc ProtobufCAsyncSvc;
typedef struct ProtobufCSyncSvc ProtobufCSyncSvc;

/* ========================================================================
 * Part 1 of 3: what both kinds of service share
 *
 * The descriptor, which says which methods stream.
 * ======================================================================== */

/** Bits of the flags of a method (see ProtobufCSvcDescriptor): the client sends a stream. */
#define PROTOBUF_C_METHOD_INPUT_STREAMING	(1u << 0)
/** The server sends a stream. */
#define PROTOBUF_C_METHOD_OUTPUT_STREAMING	(1u << 1)

/**
 * Magic value of a ProtobufCSvcDescriptor. */
#define PROTOBUF_C__SVC_DESCRIPTOR_MAGIC	0x2a4a8c1d

/**
 * What a ProtobufCAsyncSvc or ProtobufCSyncSvc knows about its service that a
 * ProtobufCServiceDescriptor (which is as it was in protobuf-c 1.x) does not:
 * which methods stream. Generated next to the ProtobufCServiceDescriptor as
 * `<service>__svc_descriptor`, and pointing to it.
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

/* ========================================================================
 * Part 2 of 3: ProtobufCAsyncSvc
 *
 * Methods take callbacks, and may have streams. A call with one response
 * ends in a ProtobufCAsyncSvcClosure; the others end in the end() or error()
 * of a stream.
 * ======================================================================== */

/**
 * The outcome of a call of a ProtobufCAsyncSvc with one response: exactly one of
 * `response` and `error` is non-NULL. Called exactly once.
 */
typedef void (*ProtobufCAsyncSvcClosure)(const ProtobufCMessage *response,
				    const ProtobufCError *error,
				    void *closure_data);
typedef void (*ProtobufCAsyncSvcDestroy)(ProtobufCAsyncSvc *);

/**
 * The arguments of ProtobufCAsyncSvc::invoke(). Which are used depends on the
 * kind of method, as its descriptor says; the others are NULL:
 *
 *     kind              input  requests  responses  closure
 *     unary             yes    -         -          yes
 *     server streaming  yes    -         yes        -
 *     client streaming  -      yes       -          yes
 *     bidirectional     -      yes       yes        -
 *
 * The caller allocates the streams, and fills in the producer's part of
 * `requests` and the consumer's part of `responses`.
 *
 * The struct is the caller's, valid only during invoke(). Members may be added
 * at the end: read one only if `struct_size` covers it.
 */
typedef struct {
	size_t struct_size;		/**< sizeof(ProtobufCAsyncInvokeData) */
	unsigned method_index;
	const ProtobufCMessage *input;
	ProtobufCPushStream *requests;
	ProtobufCPushStream *responses;
	ProtobufCAsyncSvcClosure closure;
	void *closure_data;
} ProtobufCAsyncInvokeData;

/**
 * An instance of a service whose methods take callbacks (and may have streams).
 * Unlike ProtobufCService, which is as it was in protobuf-c 1.x, only this type
 * and ProtobufCSyncSvc can call or implement a streaming method.
 */
struct ProtobufCAsyncSvc {
	/** Service descriptor. */
	const ProtobufCSvcDescriptor *descriptor;
	/**
	 * Call a method; see ProtobufCAsyncInvokeData for what is passed.
	 *
	 * The outcome always arrives exactly once: through `closure`, or by the
	 * end() or error() of `responses`, possibly before invoke() returns.
	 *
	 * When invoke() returns, the consumer's part of `requests` is filled in.
	 * The caller must then finish that stream, even if the outcome has
	 * already arrived; an error on it cancels the call.
	 */
	void (*invoke)(ProtobufCAsyncSvc *service,
		       const ProtobufCAsyncInvokeData *data);
	/** Function to destroy the service. */
	void (*destroy)(ProtobufCAsyncSvc *service);
};

/* ========================================================================
 * Part 3 of 3: ProtobufCSyncSvc
 *
 * Methods wait for the answer: a call with one response returns it, one
 * with many gives a ProtobufCPullStream.
 * ======================================================================== */

/*
 * ProtobufCSyncCallResult, the outcome of a synchronous call with one
 * response (an error and a response, exactly one of which is there), is
 * defined where ProtobufCError is.
 */

/**
 * The arguments of ProtobufCSyncSvc::invoke(). Which are used depends on
 * the kind of method, as its descriptor says; the others are NULL:
 *
 *     kind              input  requests  result  responses
 *     unary             yes    -         yes     -
 *     server streaming  yes    -         -       yes
 *     client streaming  -      yes       yes     -
 *     bidirectional     -      yes       -       yes
 *
 * `result` and `responses` point to where the outcome is stored.
 * invoke() waits for what it can: a result is complete when it returns, and
 * a stream of responses is waited on by whoever reads it.
 *
 * The struct is the caller's, valid only during invoke(). Members may be added
 * at the end: read one only if `struct_size` covers it.
 */
typedef struct {
	size_t struct_size;		/**< sizeof(ProtobufCSyncInvokeData) */
	unsigned method_index;
	const ProtobufCMessage *input;
	ProtobufCPullStream *requests;	/**< the callee closes it */
	ProtobufCSyncCallResult *result;
	ProtobufCPullStream **responses;
} ProtobufCSyncInvokeData;

/**
 * An instance of a service whose methods wait: the same methods as a
 * ProtobufCAsyncSvc, for a caller that has nothing to do until the answer
 * comes. A method with one response returns it (or an error), and one with
 * many gives a ProtobufCPullStream to read them from. A service of either
 * sort may be built on the other; that is up to whoever provides the service.
 */
struct ProtobufCSyncSvc {
	/** Service descriptor. */
	const ProtobufCSvcDescriptor *descriptor;
	/**
	 * Call a method; see ProtobufCSyncInvokeData for what is passed.
	 *
	 * A stream of requests is closed exactly once by whoever has it, the
	 * callee. A stream of responses must be closed by the caller.
	 */
	void (*invoke)(ProtobufCSyncSvc *service,
		       const ProtobufCSyncInvokeData *data);
	/**
	 * Release a response of this service's, which was valid until now (the
	 * message is known to have a valid descriptor). Services of the same
	 * sort will usually share their implementation.
	 */
	void (*free_message)(ProtobufCSyncSvc *service,
			     ProtobufCMessage *message);
	/** Function to destroy the service. */
	void (*destroy)(ProtobufCSyncSvc *service);
};

PROTOBUF_C__END_DECLS

#endif /* PROTOBUF_C_SVC_H */
