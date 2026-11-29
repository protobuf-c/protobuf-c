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
 * **Not (yet) supported**: the well-known types (`google.protobuf.Timestamp`,
 * `Any`, `Struct`, the wrappers...), which have a special JSON form: reading
 * a message that has such a field fails with
 * ::PROTOBUF_C_JSON_ERROR_UNSUPPORTED, and extensions. Writing messages as
 * JSON.
 *
 * A reader is not thread safe, but separate readers are independent.
 *
 * @{
 */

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
	/** A well-known type, which this version cannot read, or a descriptor
	 *  it cannot use (no field names). */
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

PROTOBUF_C__END_DECLS

#endif /* PROTOBUF_C_JSON_H */
