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
 * protobuf-c-yaml: writing messages as YAML. (There is no YAML parser.)
 */
#ifndef PROTOBUF_C_YAML_H
#define PROTOBUF_C_YAML_H

#include <protobuf-c/protobuf-c.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
	/** Also write the fields without presence that are zero or empty, and
	 * empty repeated fields and maps. */
	PROTOBUF_C_YAML_PRINT_EMIT_DEFAULTS = (1 << 0),
	/** The names of the .proto file instead of the JSON names. */
	PROTOBUF_C_YAML_PRINT_PROTO_NAMES = (1 << 1),
	PROTOBUF_C_YAML_PRINT_ENUMS_AS_NUMBERS = (1 << 2),
	/** Wipe the memory that the printer used. Pair it with a buffer that
	 * wipes what it held, such as the ProtobufCSecureBuffer of
	 * protobuf-c-json.h. */
	PROTOBUF_C_YAML_PRINT_SECURE = (1 << 3),
	/** Non-ASCII characters as \\x, \\u and \\U escapes (which puts the
	 * strings that hold them in double quotes). */
	PROTOBUF_C_YAML_PRINT_ASCII = (1 << 4),
	/** Begin with a `---` line, so that outputs can be concatenated into a
	 * stream of documents. */
	PROTOBUF_C_YAML_PRINT_DOCUMENT_START = (1 << 5)
} ProtobufCYamlPrintFlag;

/**
 * Finds the message type of an `Any`: called with the type name, which is what
 * follows the last '/' of the type URL, and returns the descriptor of that
 * message (which must outlive its use), or NULL if the type is not known,
 * which fails the write. (The same signature as ProtobufCJsonResolveFn.)
 */
typedef const ProtobufCMessageDescriptor *
(*ProtobufCYamlResolveFn)(void *user_data, const char *type_name);

typedef struct {
	size_t struct_size;	/**< set by ::PROTOBUF_C_YAML_PRINT_OPTIONS_INIT */
	unsigned flags;		/**< ::ProtobufCYamlPrintFlag */
	/**
	 * The version of YAML to write for: 1.0, 1.1 or 1.2 (the default).
	 * Writing fails for any other. It changes only how floating point
	 * numbers are written: before 1.2, one with an exponent has a point
	 * (`1.0e+100`, where 1.2 gets `1e+100`).
	 */
	unsigned version_major;
	unsigned version_minor;
	ProtobufCYamlResolveFn resolve;		/**< for `Any` */
	void *resolve_data;
} ProtobufCYamlPrintOptions;

#define PROTOBUF_C_YAML_PRINT_OPTIONS_INIT \
	{ sizeof(ProtobufCYamlPrintOptions), 0, 1, 2, NULL, NULL }

/**
 * Write `message` to `buffer` as one YAML document, in block style, ending
 * with a newline. `options` may be NULL.
 *
 * The data follows the protobuf JSON mapping: the names are lowerCamelCase,
 * the well-known types have the forms they have in JSON and `bytes` are
 * base64. But numbers are YAML numbers where JSON has strings: 64-bit integers
 * and integer map keys have no quotes, and the infinities and NaN of `float`
 * and `double` fields are `.inf`, `-.inf` and `.nan`.
 *
 * A string is written without quotes only where no YAML 1.1 or 1.2 parser
 * could take it for anything but that string.
 *
 * Returns false if the message cannot be written (a string that is not UTF-8,
 * a well-known type out of range, an `Any` of an unknown type, nesting too
 * deep, an unsupported version) or memory runs out; what was written to
 * `buffer` by then is not a whole document.
 */
protobuf_c_boolean protobuf_c_yaml_print(const ProtobufCMessage *message,
					 ProtobufCBuffer *buffer,
					 const ProtobufCYamlPrintOptions *options);

#ifdef __cplusplus
}
#endif

#endif
