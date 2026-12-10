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

#ifndef PROTOBUF_C_MESSAGE_UNPACK_H
#define PROTOBUF_C_MESSAGE_UNPACK_H

/**
 * \file
 * Unpacking a message with options, and learning why it failed.
 */

#include <protobuf-c/protobuf-c.h>

PROTOBUF_C__BEGIN_DECLS

/**
 * How deeply submessages may nest if no other limit is given, and always for
 * protobuf_c_message_unpack(): this many below the message itself, as in the
 * C++ library. Each level takes about a kilobyte of stack, so a small target
 * may build the library with a smaller one.
 */
#ifndef PROTOBUF_C_UNPACK_DEFAULT_MAX_DEPTH
#define PROTOBUF_C_UNPACK_DEFAULT_MAX_DEPTH	100
#endif

/** What to do with a field that the message descriptor does not know. */
typedef enum {
	/** Keep it in the message's `unknown_fields`, to be packed again. */
	PROTOBUF_C_UNKNOWN_FIELDS_KEEP = 0,
	/** Throw it away. */
	PROTOBUF_C_UNKNOWN_FIELDS_DISCARD = 1,
	/** Fail: PROTOBUF_C_ERROR_INVALID_ARGUMENT. */
	PROTOBUF_C_UNKNOWN_FIELDS_FAIL = 2
} ProtobufCUnknownFieldsPolicy;

/**
 * The options of unpacking, all of which apply to the submessages as well. A
 * zeroed one, or PROTOBUF_C_UNPACK_OPTIONS_INIT, is the defaults. The one-bit
 * options and the unused bits are one word; new options will use the unused
 * bits, which must be zero.
 */
typedef struct {
	ProtobufCAllocator *allocator;	/**< NULL: the default */
	unsigned max_depth;		/**< 0: the default */
	ProtobufCUnknownFieldsPolicy unknown_fields_policy;
	/**
	 * A field that comes with the wire type of some other type is unknown,
	 * as in the C++ library (and so is subject to the unknown fields
	 * policy), instead of being an error.
	 */
	unsigned mismatched_as_unknown : 1;
	unsigned reserved_bits : 31;	/**< 0 */
	void *reserved;			/**< NULL */
} ProtobufCUnpackOptions;

/** The options of protobuf_c_message_unpack(). */
#define PROTOBUF_C_UNPACK_OPTIONS_INIT \
	{ NULL, 0, PROTOBUF_C_UNKNOWN_FIELDS_KEEP, 0, 0, NULL }

/**
 * As protobuf_c_message_unpack(), with options.
 *
 * \param descriptor
 *      The message descriptor.
 * \param options
 *      The options, or NULL for the defaults.
 * \param len
 *      Length in bytes of the serialized message.
 * \param data
 *      Pointer to the serialized message.
 * \param[out] error
 *      NULL, or where to say why this returned NULL: it is initialized by this
 *      function, and may be released with protobuf_c_error_clear(). The code is
 *      PROTOBUF_C_ERROR_INVALID_ARGUMENT for data that is not such a message,
 *      PROTOBUF_C_ERROR_OUT_OF_RANGE for one nested too deeply, and
 *      PROTOBUF_C_ERROR_RESOURCE_EXHAUSTED if there is no memory.
 * \return
 *      The message, to be freed with protobuf_c_message_free_unpacked() and
 *      the same allocator, or NULL.
 */
PROTOBUF_C__API
ProtobufCMessage *
protobuf_c_message_unpack_with_options(const ProtobufCMessageDescriptor *descriptor,
				       const ProtobufCUnpackOptions *options,
				       size_t len, const uint8_t *data,
				       ProtobufCError *error);

PROTOBUF_C__END_DECLS

#endif /* PROTOBUF_C_MESSAGE_UNPACK_H */
