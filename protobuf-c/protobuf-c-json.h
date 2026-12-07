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
 * \brief protobuf-c public API for reading messages from JSON.
 */

#ifndef PROTOBUF_C_JSON_H
#define PROTOBUF_C_JSON_H

#include <stddef.h>
#include <stdint.h>

#include "protobuf-c.h"

PROTOBUF_C__BEGIN_DECLS

/**
 * \defgroup json Reading messages from JSON
 *
 * A streaming reader for the canonical JSON mapping of protobuf messages
 * (https://protobuf.dev/programming-guides/json/). Feed it text in pieces of
 * any size; it calls you back for each message it completes:
 *
~~~{.c}
static protobuf_c_boolean
on_message(const ProtobufCMessage *m, void *user_data)
{
        const Person *p = (const Person *) m;
        printf("%s\n", p->name);
        return 1;                          // keep going
}

...
ProtobufCJsonReaderOptions o = PROTOBUF_C_JSON_READER_OPTIONS_INIT;
o.descriptor = &person__descriptor;
o.on_message = on_message;
ProtobufCJsonReader *r = protobuf_c_json_reader_new(&o);
while ((n = read(fd, buf, sizeof buf)) > 0)
        if (!protobuf_c_json_reader_feed(r, buf, n))
                break;
if (!protobuf_c_json_reader_finish(r))
        fprintf(stderr, "%s\n", protobuf_c_json_reader_error(r)->message);
protobuf_c_json_reader_free(r);
~~~
 *
 * The input is a sequence of JSON objects, each of which becomes one message
 * of the reader's type: a single object, objects one after the other, or
 * "JSON lines" (any whitespace, newlines included, may separate them; nothing
 * else may). Set ::PROTOBUF_C_JSON_READER_SINGLE_VALUE to accept exactly one.
 *
 * **Ownership.** The message handed to the callback, and everything it points
 * to (strings, byte arrays, repeated fields, submessages), is owned by the
 * reader and valid only until the callback returns: copy what you keep (for
 * instance by packing it and unpacking the result, or by copying the fields
 * you need). Never free it, and never call
 * protobuf_c_message_free_unpacked() on it. This is what makes a free function
 * unnecessary, and what makes ::PROTOBUF_C_JSON_READER_SECURE possible.
 *
 * **Secure mode.** With ::PROTOBUF_C_JSON_READER_SECURE, the reader overwrites
 * with zeros every byte of memory it used (the text it buffered, the message,
 * and what the message points to) after the callback returns, and before
 * giving it back to the allocator, in a way the compiler cannot optimize away.
 * It cannot reach what is not its own: the buffer you passed to
 * protobuf_c_json_reader_feed() (clear it yourself), copies you made in the
 * callback, and registers or stack slots that held a number or a pointer.
 *
 * **What is accepted.** Fields are matched by their JSON name (the
 * lowerCamelCase of the field's name, or its `json_name` option) or by their
 * name as in the .proto file. `null` leaves a field unset. 64-bit integers
 * may be numbers or strings; any integer type accepts a number written with
 * a fraction or exponent if its value is integral (`1e3`, `2.0`). `float` and
 * `double` also take "NaN", "Infinity" and "-Infinity". Enums take a value
 * name or a number, `bytes` take base64 (standard or URL-safe alphabet, with
 * or without padding), maps take objects (their keys are strings of the key
 * type), and repeated fields take arrays. A field given twice is an error, as
 * is more than one member of a oneof, or a missing `required` field. Strings
 * are checked with protobuf_c_validate_utf8 for fields that ask for it (see
 * \ref utf8), and must not hold a NUL.
 *
 * **Well-known types** have their own JSON forms, and are recognized by the
 * name of their descriptor (so you use the code generated from the .proto files
 * that come with protoc, as for any message): `Timestamp` is an RFC 3339 string,
 * `Duration` a string like "3.5s", `FieldMask` a comma separated string of
 * camelCase paths, the wrappers (`Int32Value`...) the bare value or `null`,
 * `Struct`, `Value` and `ListValue` any JSON object, value and array (a `null`
 * where a `Value` is expected is its `null_value`), and `Any` an object with
 * an `"@type"` member (see ::ProtobufCJsonResolveFn for how its type is found).
 * These forms are not objects, with the exception of `Struct` and `Any`, so
 * apart from those two they work as fields, elements and map values, not as the
 * type of the reader's top-level messages. Extensions are not supported.
 *
 * A reader is not thread safe, but separate readers are independent.
 *
 * @{
 */

/**
 * Finds the message type of an `Any`: called with the type name, which is what
 * follows the last '/' of the "@type" URL ("foo.Bar" for
 * "type.googleapis.com/foo.Bar"), and returns the descriptor of that message
 * (which must outlive its use), or NULL if the type is not known, which fails
 * the read or the write. protobuf_c_json_resolve_in_list() is a ready-made one.
 */
typedef const ProtobufCMessageDescriptor *
(*ProtobufCJsonResolveFn)(void *user_data, const char *type_name);

/** The data for protobuf_c_json_resolve_in_list(). */
typedef struct {
	size_t n_descriptors;
	const ProtobufCMessageDescriptor *const *descriptors;
} ProtobufCJsonDescriptorList;

/**
 * A ProtobufCJsonResolveFn that looks the name up in a
 * ProtobufCJsonDescriptorList, which is passed as `user_data`:
 *
~~~{.c}
static const ProtobufCMessageDescriptor *const known[] = {
        &foo__bar__descriptor, &foo__baz__descriptor
};
static const ProtobufCJsonDescriptorList list = { 2, known };
o.resolve = protobuf_c_json_resolve_in_list;
o.resolve_data = (void *) &list;
~~~
 */
PROTOBUF_C__API
const ProtobufCMessageDescriptor *
protobuf_c_json_resolve_in_list(void *list, const char *type_name);

typedef struct ProtobufCJsonReader ProtobufCJsonReader;
typedef struct ProtobufCJsonReaderOptions ProtobufCJsonReaderOptions;
typedef struct ProtobufCJsonError ProtobufCJsonError;

/** Why reading failed. */
typedef enum {
	PROTOBUF_C_JSON_ERROR_NONE = 0,
	/** Not JSON, or not an object where one is needed. */
	PROTOBUF_C_JSON_ERROR_SYNTAX,
	/** The input ended in the middle of a value (protobuf_c_json_reader_finish()). */
	PROTOBUF_C_JSON_ERROR_INCOMPLETE,
	/** Anything but whitespace after the one value of a SINGLE_VALUE reader. */
	PROTOBUF_C_JSON_ERROR_TRAILING,
	/** Nested deeper than `max_depth`. */
	PROTOBUF_C_JSON_ERROR_TOO_DEEP,
	/** A value longer than `max_value_size`. */
	PROTOBUF_C_JSON_ERROR_TOO_LARGE,
	/** A JSON value of the wrong kind for its field (a string for a message...). */
	PROTOBUF_C_JSON_ERROR_TYPE,
	/** A number out of range for its type, or not integral. */
	PROTOBUF_C_JSON_ERROR_RANGE,
	/** A name that is not a field of the message (unless ignored). */
	PROTOBUF_C_JSON_ERROR_UNKNOWN_FIELD,
	/** An enum value that the enum does not have (unless ignored). */
	PROTOBUF_C_JSON_ERROR_UNKNOWN_ENUM,
	/** A field given more than once. */
	PROTOBUF_C_JSON_ERROR_DUPLICATE,
	/** More than one member of a oneof. */
	PROTOBUF_C_JSON_ERROR_ONEOF,
	/** A `required` field is missing. */
	PROTOBUF_C_JSON_ERROR_REQUIRED,
	/** Invalid base64 in a `bytes` field. */
	PROTOBUF_C_JSON_ERROR_BASE64,
	/** A string that is not valid UTF-8 (or is not allowed to hold NUL). */
	PROTOBUF_C_JSON_ERROR_UTF8,
	/** A descriptor it cannot use (no field names, or not shaped like the
	 *  well-known type it is named for), a type of an `Any` that the
	 *  resolver does not know, or a message that is not a JSON object as
	 *  the top level type. */
	PROTOBUF_C_JSON_ERROR_UNSUPPORTED,
	/** The callback returned false. */
	PROTOBUF_C_JSON_ERROR_ABORTED,
	/** Out of memory. */
	PROTOBUF_C_JSON_ERROR_NOMEM
} ProtobufCJsonErrorCode;

/** What went wrong, and where. */
struct ProtobufCJsonError {
	ProtobufCJsonErrorCode code;
	/** Bytes from the start of the stream (0 based). */
	uint64_t offset;
	/** Line (1 based) and column in bytes (1 based) of that byte. */
	uint64_t line, column;
	/** A description naming the field, never quoting a value. */
	char message[192];
};

/**
 * Called with each complete message. See the notes on ownership above: the
 * message lives only until this returns. Return true to go on; false stops the
 * reading: the feed or finish call that was running returns false with the
 * error ::PROTOBUF_C_JSON_ERROR_ABORTED. The callback must not call functions
 * of the reader that is calling it.
 */
typedef protobuf_c_boolean (*ProtobufCJsonMessageFn)(const ProtobufCMessage *message,
						     void *user_data);

typedef enum {
	/**
	 * Wipe all memory the reader used, as described above. Costs one pass
	 * over that memory.
	 */
	PROTOBUF_C_JSON_READER_SECURE = (1 << 0),
	/** Skip object members that are not fields of the message instead of
	 *  failing. They still have to be valid JSON. */
	PROTOBUF_C_JSON_READER_IGNORE_UNKNOWN_FIELDS = (1 << 1),
	/** Treat an enum name that the enum does not have, and a number that a
	 *  closed enum does not have, as `null` instead of failing. */
	PROTOBUF_C_JSON_READER_IGNORE_UNKNOWN_ENUM_VALUES = (1 << 2),
	/** Accept exactly one value: anything but whitespace after it is an
	 *  error (::PROTOBUF_C_JSON_ERROR_TRAILING), and so is no value at all,
	 *  when the input is finished. */
	PROTOBUF_C_JSON_READER_SINGLE_VALUE = (1 << 3)
} ProtobufCJsonReaderFlag;

/**
 * Settings of a reader. Set `struct_size` to the size of the struct (the _INIT
 * macro does), so that fields may be added later, and leave the fields you do
 * not use zero.
 */
struct ProtobufCJsonReaderOptions {
	/** sizeof(ProtobufCJsonReaderOptions). */
	size_t struct_size;
	/** Required: the type of the messages the input holds. */
	const ProtobufCMessageDescriptor *descriptor;
	/** Required: called with each message. */
	ProtobufCJsonMessageFn on_message;
	/** Passed to `on_message`. */
	void *user_data;
	/** Zero or more ::ProtobufCJsonReaderFlag. */
	unsigned flags;
	/** How deeply JSON may nest, counting the message itself as 1; 0 means
	 *  100. */
	unsigned max_depth;
	/** The longest single value, in bytes of text: a value that is longer
	 *  fails with ::PROTOBUF_C_JSON_ERROR_TOO_LARGE; 0 means 16 MiB. The
	 *  reader holds at most this much text, and a message made from it
	 *  takes about as much again. */
	size_t max_value_size;
	/** Where memory comes from; NULL means malloc and free. */
	ProtobufCAllocator *allocator;
	/** Finds the types of `Any` messages; without it, an `Any` that has
	 *  an "@type" cannot be read. */
	ProtobufCJsonResolveFn resolve;
	void *resolve_data;
};

#define PROTOBUF_C_JSON_READER_OPTIONS_INIT \
	{ sizeof(ProtobufCJsonReaderOptions) }

/**
 * Create a reader. Returns NULL if `options` is unusable (no descriptor or
 * callback) or on out of memory.
 */
PROTOBUF_C__API
ProtobufCJsonReader *
protobuf_c_json_reader_new(const ProtobufCJsonReaderOptions *options);

/**
 * Give the reader the next `len` bytes of the input, in any piece sizes
 * (splitting a value anywhere, even inside a string or a UTF-8 sequence,
 * makes no difference). Calls `on_message` for each message the bytes
 * complete, in order. Returns true, or false if the input is bad or the
 * callback said to stop: see protobuf_c_json_reader_error(). After a failure
 * the reader fails every further call the same way.
 */
PROTOBUF_C__API
protobuf_c_boolean
protobuf_c_json_reader_feed(ProtobufCJsonReader *reader,
			    const void *data, size_t len);

/**
 * Tell the reader the input has ended. Returns false if a value is
 * unfinished (::PROTOBUF_C_JSON_ERROR_INCOMPLETE) or, for a reader with
 * ::PROTOBUF_C_JSON_READER_SINGLE_VALUE, if there was none.
 */
PROTOBUF_C__API
protobuf_c_boolean
protobuf_c_json_reader_finish(ProtobufCJsonReader *reader);

/** The error of the last call that returned false, or code NONE. Valid until
 *  the reader is freed. */
PROTOBUF_C__API
const ProtobufCJsonError *
protobuf_c_json_reader_error(const ProtobufCJsonReader *reader);

/** Free the reader (wiping its memory, if it is secure). NULL is allowed. */
PROTOBUF_C__API
void
protobuf_c_json_reader_free(ProtobufCJsonReader *reader);

/** @} */

/**
 * \defgroup jsonwrite Writing messages as JSON
 *
 * protobuf_c_json_write() writes a message in the canonical JSON mapping, the
 * inverse of the reader: field names in lowerCamelCase (or the `json_name`
 * option), 64-bit integers as strings, enums by name, `bytes` as padded base64,
 * `NaN`/`Infinity` as strings, maps as objects, and only the fields that are
 * set. Floating point numbers are written with the fewest digits that read
 * back as the same value. Unknown fields are not written.
 *
~~~{.c}
uint8_t pad[256];
ProtobufCBufferSimple out = PROTOBUF_C_BUFFER_SIMPLE_INIT(pad);
ProtobufCJsonWriteOptions o = PROTOBUF_C_JSON_WRITE_OPTIONS_INIT;
o.flags = PROTOBUF_C_JSON_WRITE_PRETTY;
if (protobuf_c_json_write(&msg.base, (ProtobufCBuffer *) &out, &o))
        fwrite(out.data, 1, out.len, stdout);
PROTOBUF_C_BUFFER_SIMPLE_CLEAR(&out);
~~~
 *
 * @{
 */

typedef enum {
	/** Indent with two spaces and put each member and element on a line.
	 *  The default is compact: no white space at all. */
	PROTOBUF_C_JSON_WRITE_PRETTY = (1 << 0),
	/** Also write the fields that are not set and have no presence: the
	 *  zero of a proto3 scalar, an empty string, and empty repeated fields
	 *  and maps. Unset messages and optional fields are still left out. */
	PROTOBUF_C_JSON_WRITE_EMIT_DEFAULTS = (1 << 1),
	/** Use the field names of the .proto file (`snake_case`) instead of the
	 *  JSON names. The reader takes either. */
	PROTOBUF_C_JSON_WRITE_PROTO_NAMES = (1 << 2),
	/** Write enums as numbers instead of names. */
	PROTOBUF_C_JSON_WRITE_ENUMS_AS_NUMBERS = (1 << 3),
	/** End with a newline, which makes a sequence of writes JSON lines
	 *  (use it without ::PROTOBUF_C_JSON_WRITE_PRETTY). */
	PROTOBUF_C_JSON_WRITE_NEWLINE = (1 << 4),
	/** Overwrite with zeros, before returning, the memory the writer used
	 *  besides the output: its staging buffer, the scratch it formats
	 *  numbers in, and the copies it makes of the messages inside an `Any`.
	 *  The output goes to your buffer, which is yours to protect: see
	 *  ::ProtobufCSecureBuffer. The C library's own internals (what
	 *  snprintf() used) and the registers are out of reach. */
	PROTOBUF_C_JSON_WRITE_SECURE = (1 << 5)
} ProtobufCJsonWriteFlag;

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

/** Settings for protobuf_c_json_write(). Set `struct_size` (the _INIT macro
 *  does) and leave the fields you do not use zero. */
typedef struct {
	/** sizeof(ProtobufCJsonWriteOptions). */
	size_t struct_size;
	/** Zero or more ::ProtobufCJsonWriteFlag, or'd together. */
	unsigned flags;
	/** Finds the types of `Any` messages (see ::ProtobufCJsonResolveFn);
	 *  without it, an `Any` that holds something cannot be written. */
	ProtobufCJsonResolveFn resolve;
	void *resolve_data;
} ProtobufCJsonWriteOptions;

#define PROTOBUF_C_JSON_WRITE_OPTIONS_INIT { sizeof(ProtobufCJsonWriteOptions) }

/**
 * Append `message` as JSON to `buffer`. `options` may be NULL, for compact
 * output with no `Any` resolver. Returns false if the message cannot be
 * written: a string that is not valid UTF-8 (JSON has no way to hold it), a
 * `Timestamp` or `Duration` out of range, an `Any` whose type is not known (see
 * ::ProtobufCJsonWriteOptions::resolve), a descriptor without field names, or
 * nesting deeper than 500. The buffer may then hold part of the output, so
 * write into a buffer you can discard, like a ProtobufCBufferSimple.
 */
PROTOBUF_C__API
protobuf_c_boolean
protobuf_c_json_write(const ProtobufCMessage *message, ProtobufCBuffer *buffer,
		      const ProtobufCJsonWriteOptions *options);

/** @} */

PROTOBUF_C__END_DECLS

#endif /* PROTOBUF_C_JSON_H */
