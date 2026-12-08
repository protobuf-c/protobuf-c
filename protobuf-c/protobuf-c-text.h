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

/*! \file
 * \brief protobuf-c public API for the protobuf text format.
 */

#ifndef PROTOBUF_C_TEXT_H
#define PROTOBUF_C_TEXT_H

#include <stddef.h>
#include <stdint.h>

#include <protobuf-c/protobuf-c.h>
#include "protobuf-c-json.h"

PROTOBUF_C__BEGIN_DECLS

/**
 * \defgroup text Parsing and printing the text format
 *
 * The protobuf text format (https://protobuf.dev/reference/protobuf/textformat-spec/),
 * the human-readable form of a message that `.textproto` files, `protoc
 * --encode` and logs use:
 *
~~~
# a comment
name: "Ada"
id: 42
tags: ["a", "b"]
address { street: "1 Main St" zip: 12345 }
~~~
 *
 * The API is that of the JSON parser and printer (protobuf-c-json.h): a parser
 * that takes the text in pieces and calls you back with the message, which it
 * owns until you return (so there is nothing to free), with a secure mode that
 * wipes everything it used; and a printer that appends to a ProtobufCBuffer.
 *
 * **Parsing.** A text format file is one message, so a parser gives you one
 * message, at protobuf_c_text_parser_finish() (the text is kept until then,
 * and a message cannot be told to be complete earlier). Fields may be in any
 * order and are named as in the .proto file. `:` is needed before a scalar and
 * optional before a message or a list of messages; `{ }` and `< >` are the
 * same; fields may end in `;` or `,`; a repeated field is given as lines, as
 * a list (`f: [1, 2]`) or both; comments run from `#` to the end of the line;
 * strings may be '...' or "...", are concatenated when adjacent and have the
 * usual escapes (`\n`, `\xHH`, `\ooo`, `\uXXXX`...). Numbers may be decimal,
 * hex (`0x1f`) or octal (`017`); floating point also takes `inf`, `-inf`,
 * `nan` (any case) and an `f` suffix; a bool is `true`, `True`, `t`, `1` or
 * `false`, `False`, `f`, `0`; an enum is a name or a number. A map is a
 * repeated message with `key` and `value`, either may be left out, and the last
 * of equal keys wins. A field that is not repeated may be given once, and only
 * one member of a oneof may be set. Not supported: extensions (protobuf-c has
 * none) and groups. A
 * `google.protobuf.Any` may be written expanded, `[type.googleapis.com/pkg.Msg]
 * { ... }`, if a resolver can find the type (see ::ProtobufCJsonResolveFn).
 *
 * **Printing.** One field to a line, indented two spaces for each level of
 * nesting, in the order of the field numbers, as the C++ library does; the
 * options below make a single line, list syntax for repeated scalars, and
 * so on.
 *
 * @{
 */

typedef struct ProtobufCTextParser ProtobufCTextParser;
typedef struct ProtobufCTextParserOptions ProtobufCTextParserOptions;
typedef struct ProtobufCTextError ProtobufCTextError;

/** Why reading failed. */
typedef enum {
	PROTOBUF_C_TEXT_ERROR_NONE = 0,
	/** Not valid text format. */
	PROTOBUF_C_TEXT_ERROR_SYNTAX,
	/** A name that is not a field of the message (unless ignored). */
	PROTOBUF_C_TEXT_ERROR_UNKNOWN_FIELD,
	/** An enum value that the enum does not have (unless ignored). */
	PROTOBUF_C_TEXT_ERROR_UNKNOWN_ENUM,
	/** A value of the wrong kind for its field (a string for a number...). */
	PROTOBUF_C_TEXT_ERROR_TYPE,
	/** A number out of range for its type. */
	PROTOBUF_C_TEXT_ERROR_RANGE,
	/** A field that is not repeated, given twice. */
	PROTOBUF_C_TEXT_ERROR_DUPLICATE,
	/** More than one member of a oneof. */
	PROTOBUF_C_TEXT_ERROR_ONEOF,
	/** A `required` field is missing (unless partial messages are allowed). */
	PROTOBUF_C_TEXT_ERROR_REQUIRED,
	/** A string that is not valid UTF-8, or holds a NUL where it cannot. */
	PROTOBUF_C_TEXT_ERROR_UTF8,
	/** Nested deeper than `max_depth`. */
	PROTOBUF_C_TEXT_ERROR_TOO_DEEP,
	/** More text than `max_size`. */
	PROTOBUF_C_TEXT_ERROR_TOO_LARGE,
	/** Valid, but not supported: an extension, a group, an Any of a type
	 *  that cannot be found. */
	PROTOBUF_C_TEXT_ERROR_UNSUPPORTED,
	/** The callback returned false. */
	PROTOBUF_C_TEXT_ERROR_ABORTED,
	/** Out of memory. */
	PROTOBUF_C_TEXT_ERROR_NOMEM
} ProtobufCTextErrorCode;

/** What went wrong, and where. */
struct ProtobufCTextError {
	ProtobufCTextErrorCode code;
	/** Bytes from the start of the text (0 based). */
	uint64_t offset;
	/** Line (1 based) and column in bytes (1 based) of that byte. */
	uint64_t line, column;
	/** A description naming the field, never quoting a value. */
	char message[192];
};

/**
 * Called with the message. It lives until this returns (see the notes on
 * ownership in protobuf-c-json.h). Return true to go on; false makes the call
 * that was running return false with ::PROTOBUF_C_TEXT_ERROR_ABORTED.
 */
typedef protobuf_c_boolean (*ProtobufCTextMessageFn)(const ProtobufCMessage *message,
						     void *user_data);

typedef enum {
	/** Wipe all memory the parser used, and the text it kept, after the
	 *  callback has returned, in a way the compiler cannot optimize away. */
	PROTOBUF_C_TEXT_PARSER_SECURE = (1 << 0),
	/** Skip fields that are not fields of the message instead of failing.
	 *  They still have to be valid text format. */
	PROTOBUF_C_TEXT_PARSER_IGNORE_UNKNOWN_FIELDS = (1 << 1),
	/** Leave a field unset if its enum value is one that the enum does not
	 *  have (a name; a number, if the enum is closed), instead of failing. */
	PROTOBUF_C_TEXT_PARSER_IGNORE_UNKNOWN_ENUM_VALUES = (1 << 2),
	/** Do not fail if a `required` field is missing. */
	PROTOBUF_C_TEXT_PARSER_ALLOW_PARTIAL = (1 << 3)
} ProtobufCTextParserFlag;

/** Settings of a parser: set `struct_size` (the _INIT macro does) and leave
 *  what you do not use zero. */
struct ProtobufCTextParserOptions {
	/** sizeof(ProtobufCTextParserOptions). */
	size_t struct_size;
	/** Required: the type of the message. */
	const ProtobufCMessageDescriptor *descriptor;
	/** Required: called with the message. */
	ProtobufCTextMessageFn on_message;
	void *user_data;
	/** Zero or more ::ProtobufCTextParserFlag. */
	unsigned flags;
	/** How deeply messages may nest; 0 means 100. */
	unsigned max_depth;
	/** The most text to take, in bytes; 0 means 64 MiB. */
	size_t max_size;
	/** Where memory comes from; NULL means malloc and free. */
	ProtobufCAllocator *allocator;
	/** Finds the types of `Any` messages written expanded; without it
	 *  they cannot be read. */
	ProtobufCJsonResolveFn resolve;
	void *resolve_data;
};

#define PROTOBUF_C_TEXT_PARSER_OPTIONS_INIT \
	{ sizeof(ProtobufCTextParserOptions) }

/** Create a parser. NULL if `options` is unusable or memory is out. */
PROTOBUF_C__API
ProtobufCTextParser *
protobuf_c_text_parser_new(const ProtobufCTextParserOptions *options);

/**
 * Give the parser the next `len` bytes of the text, in pieces of any size.
 * Returns false if there is too much text or the parser has failed.
 */
PROTOBUF_C__API
protobuf_c_boolean
protobuf_c_text_parser_feed(ProtobufCTextParser *parser, const void *data, size_t len);

/**
 * The text has ended: parse it and call `on_message` with the message (an
 * empty text is the empty message). Returns false if the text is bad (see
 * protobuf_c_text_parser_error()) or the callback said to stop.
 */
PROTOBUF_C__API
protobuf_c_boolean
protobuf_c_text_parser_finish(ProtobufCTextParser *parser);

/** The error of the call that returned false, or code NONE. */
PROTOBUF_C__API
const ProtobufCTextError *
protobuf_c_text_parser_error(const ProtobufCTextParser *parser);

/** Free the parser (wiping its memory, if it is secure). NULL is allowed. */
PROTOBUF_C__API
void
protobuf_c_text_parser_free(ProtobufCTextParser *parser);

/**
 * Read a whole text: create a parser, feed it `len` bytes, finish, free it.
 * `error` may be NULL.
 */
PROTOBUF_C__API
protobuf_c_boolean
protobuf_c_text_parse(const ProtobufCTextParserOptions *options, const char *text,
		     size_t len, ProtobufCTextError *error);

typedef enum {
	/** Everything on one line, fields separated by a space. */
	PROTOBUF_C_TEXT_PRINT_SINGLE_LINE = (1 << 0),
	/** Write the characters of a `string` field that are valid UTF-8 as
	 *  they are, instead of as octal escapes of their bytes (`bytes` are
	 *  always escaped). */
	PROTOBUF_C_TEXT_PRINT_UTF8 = (1 << 1),
	/** Write a repeated field of scalars as a list on one line
	 *  (`f: [1, 2, 3]`) instead of a line for each value. */
	PROTOBUF_C_TEXT_PRINT_LIST_SYNTAX = (1 << 2),
	/** Write the fields that are not set and have no presence (the zero of
	 *  a proto3 scalar...). Unset messages and optional fields are not. */
	PROTOBUF_C_TEXT_PRINT_EMIT_DEFAULTS = (1 << 3),
	/** Write the entries of maps ordered by key, as the C++ library does
	 *  (the order of the message is not that of the keys). */
	PROTOBUF_C_TEXT_PRINT_SORT_MAPS = (1 << 4),
	/** Write an `Any` whose type the resolver finds expanded
	 *  (`[type.googleapis.com/pkg.Msg] { ... }`). */
	PROTOBUF_C_TEXT_PRINT_EXPAND_ANY = (1 << 5),
	/** Wipe the printer's own memory (see ::PROTOBUF_C_JSON_PRINT_SECURE). */
	PROTOBUF_C_TEXT_PRINT_SECURE = (1 << 6)
} ProtobufCTextPrintFlag;

/** Settings of protobuf_c_text_print(). */
typedef struct {
	/** sizeof(ProtobufCTextPrintOptions). */
	size_t struct_size;
	/** Zero or more ::ProtobufCTextPrintFlag. */
	unsigned flags;
	/** Finds the types of `Any` messages, for ::PROTOBUF_C_TEXT_PRINT_EXPAND_ANY. */
	ProtobufCJsonResolveFn resolve;
	void *resolve_data;
} ProtobufCTextPrintOptions;

#define PROTOBUF_C_TEXT_PRINT_OPTIONS_INIT { sizeof(ProtobufCTextPrintOptions) }

/**
 * Append `message` in text format to `buffer`. `options` may be NULL. Returns
 * false if it cannot be written: a string that is not valid UTF-8 (a `string`
 * field must be), nesting deeper than 500, or out of memory. The buffer may
 * then hold part of the output. (An `Any` that cannot be expanded is written
 * as its `type_url` and `value`.)
 */
PROTOBUF_C__API
protobuf_c_boolean
protobuf_c_text_print(const ProtobufCMessage *message, ProtobufCBuffer *buffer,
		      const ProtobufCTextPrintOptions *options);

/** @} */

PROTOBUF_C__END_DECLS

#endif /* PROTOBUF_C_TEXT_H */
