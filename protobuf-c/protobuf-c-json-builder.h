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
 * The builder: what the JSON lexer feeds, one event at a time, to make
 * messages. Internal (not installed).
 *
 * Memory. Everything the messages need lives in "pads": growable buffers that
 * are emptied, not freed, when a message has been handed out, so after a few
 * messages they are big enough and nothing is allocated any more. There is
 * one set of pads per nesting level of messages (the root message is level
 * 0, its submessages level 1, and so on):
 *
 *     messages   the messages of that level, one after the other
 *     repeated   the arrays of the repeated fields of those messages
 *     str        the bytes of their strings and byte strings
 *
 * A pad that has to grow may move, and then the pointers into it, which are
 * in the messages of the same level (arrays, strings) or of the level above
 * (submessages), are corrected on the spot: see the move_* functions in the
 * .c file. A pointer is changed only if it points into the old block, so
 * fields that point elsewhere (defaults) are left alone.
 *
 * The builder keeps the message in a valid state at every step (a repeated
 * field's count and pointer are updated with every element), which is what
 * lets the move code scan the messages without knowing what is half done.
 *
 * Usage: builder_begin_object() for the root, then for each member
 * builder_append_field_name() followed by a value (append_number,
 * append_string, set_bool, set_null, a nested object or an array), builder_end_object(); when
 * builder_done() is true, builder_root() is the message, valid until
 * builder_reset().
 */

#ifndef PROTOBUF_C_JSON_BUILDER_H
#define PROTOBUF_C_JSON_BUILDER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <protobuf-c/protobuf-c.h>

#include "protobuf-c-json.h"

typedef struct Builder Builder;

typedef enum {
	BUILDER_OK = 0,
	BUILDER_ERROR		/* see builder_error() */
} BuilderResult;

typedef struct {
	/** PROTOBUF_C_JSON_PARSER_* flags (SECURE, IGNORE_UNKNOWN_*) */
	unsigned flags;
	/** How many messages may be open at once; 0 means 100. */
	unsigned max_depth;
	/** Smallest size of a pad, in bytes: 0 means 256. (Tests make it tiny.) */
	size_t min_pad_size;
	ProtobufCAllocator *allocator;
	/** Finds the message type of an Any by name (see ProtobufCJsonResolveFn);
	 *  without it, an Any with a content cannot be read. */
	ProtobufCJsonResolveFn resolve;
	void *resolve_data;
	/** If not NULL, filled in when builder_new() fails. */
	ProtobufCJsonError *error;
} BuilderOptions;

/* NULL on failure (out of memory, or the messages have two different
 * descriptors for google.protobuf.Any: see options->error). The one descriptor
 * of Any is found here, so that an Any is known by its descriptor alone. */
Builder *builder_new(const ProtobufCMessageDescriptor *root,
		     const BuilderOptions *options);
void builder_free(Builder *b);

/* After an error, or when the root message has been used. Keeps the memory
 * (wiping it in secure mode). */
void builder_reset(Builder *b);

/* What went wrong with the last BUILDER_ERROR: code and a message that names
 * the field and never quotes a value. */
const ProtobufCJsonError *builder_error(const Builder *b);

/* --- The structure ---------------------------------------------------------
 * Visible so that the parser can hold a builder in itself, not behind a
 * pointer. Nothing outside builder.c and the parser looks at it. */

/* A buffer that grows and is emptied, not freed. */
typedef struct {
	size_t allocated;	/* bytes */
	size_t cur_size;	/* bytes in use */
	uint8_t *data;
} Pad;

/* Messages that the JSON has no braces for, which close themselves. */
typedef enum {
	IMPL_NONE = 0,
	IMPL_ENTRY,		/* the entry of a map: ends when its value does */
	IMPL_AUTO,		/* a wrapper, or a Value: it has one value, then it ends */
	IMPL_STRUCT,		/* a Struct: is the {} of its map, ends with it */
	IMPL_LIST,		/* a ListValue: is the [] of its array, ends with it */
	IMPL_ANY		/* an Any: ends with the object, whose content is made by a child builder */
} ImplicitKind;

typedef struct {
	Pad messages;			/* messages of this level, back to back,
					   each PAD_ROUND_UP(sizeof_message) */
	Pad repeated;			/* arrays of their repeated fields */
	Pad str;			/* their strings and byte strings */

	ProtobufCMessage *cur_message;	/* the one that is open */
	const ProtobufCFieldDescriptor *cur_field;	/* the one whose value is next */
	bool in_array;			/* in the [] of cur_field */
	bool in_map;			/* in the {} of cur_field, a map: the names are keys */
	uint8_t implicit;		/* ImplicitKind */
	unsigned next_field;		/* the field after the last one that a member named: where to look first */
	uint8_t entry_stage;		/* of a map entry: 0 reading the key, 1 the value is next or being read */
	size_t str_start;		/* offset in str of the string being read */
	uint8_t *seen;			/* per field of cur_message: 0, 1 for
					   null, 2 for a value */
	size_t seen_cap;
} Level;

/* A type that an Any has held, with the holder message that it needs if
 * its JSON is not an object. */
typedef struct AnyType AnyType;
struct AnyType {
	const ProtobufCMessageDescriptor *inner;
	bool use_holder;
	ProtobufCMessageDescriptor md;		/* the holder: one field `value` of inner */
	ProtobufCFieldDescriptor fd;
	AnyType *next;
};

struct Builder {
	const ProtobufCMessageDescriptor *root_desc;
	unsigned flags;
	unsigned max_depth;
	size_t min_pad;
	ProtobufCAllocator alloc;
	bool secure;

	Level *levels;
	unsigned n_levels;		/* allocated */
	unsigned depth;			/* messages open: the current level is depth-1 */
	bool done;

	/* Skipping the value of a field that is to be ignored. */
	bool skip_on;
	unsigned skip_depth;

	/* Any: the one descriptor of google.protobuf.Any that there is (found
	 * when the builder is made), how its types are found, and the child
	 * builder that gets the events of the content, while `redir`. */
	const ProtobufCMessageDescriptor *any_desc;
	ProtobufCJsonResolveFn resolve;
	void *resolve_data;
	AnyType *any_types;
	Builder *child;
	bool redir;
	unsigned redir_depth;
	const AnyType *redir_type;
	bool is_any_child;		/* this is the child of a builder, for the content of an Any */
	bool redir_bd;			/* the content is of a message stored as binary data, not an Any */

	/* skip_on || redir: one flag for every call to test */
	bool special;

	/* Field names and numbers that come in pieces (never both at once). */
	Pad tmp;

	size_t n_moves;
	ProtobufCJsonError error;
};

/* In place, for a builder that is part of another structure: builder_init() makes
 * the one that is given (false on failure, as builder_new() returns NULL), and
 * builder_clear() frees what it holds and wipes it, if secure, but not itself. */
bool builder_init(Builder *b, const ProtobufCMessageDescriptor *root,
		  const BuilderOptions *options);
void builder_clear(Builder *b);

/* --- Messages ------------------------------------------------------------ */

/* At '{'. The first one is the root; later ones are the value of the current
 * field (or an element of it, in an array). */
BuilderResult builder_begin_object(Builder *b);

/* At '}': checks that the required fields are there. */
BuilderResult builder_end_object(Builder *b);

/* True when the root's '}' has been seen. */
bool builder_done(const Builder *b);
const ProtobufCMessage *builder_root(const Builder *b);

/* How many messages are open (so, whether we are at the top). */
unsigned builder_depth(const Builder *b);

/* --- Fields -------------------------------------------------------------- */

/* The name of the next member, in as many pieces as the input gives it, with
 * its escapes still in it. `starting` on the first piece, `done` on the last
 * (both, for a name that is whole: then no copy is made); `escaped` is true if
 * the name, all of it, has a backslash in it, which the lexer knows (it matters
 * only with `done`). At `done` the field
 * is looked up (by its JSON name, or its name in the .proto) and becomes
 * cur_field. In a map (see below) the name is the key of a new entry.
 *
 * A name that is not a field is an error, unless IGNORE_UNKNOWN_FIELDS is
 * set: then it returns OK, and the builder skips the value that follows
 * (the calls for it, objects and arrays included, are counted and ignored)
 * so the caller needs no skipping state of its own. */
BuilderResult builder_append_field_name(Builder *b, const char *bytes, size_t len,
					bool starting, bool done, bool escaped);

/* The field whose value is expected, or NULL; and whether we are inside the
 * [] of a repeated field (then the values are its elements). The lexer
 * can use them to know what to expect. */
const ProtobufCFieldDescriptor *builder_cur_field(const Builder *b);
bool builder_in_array(const Builder *b);

BuilderResult builder_begin_array(Builder *b);
BuilderResult builder_end_array(Builder *b);

/* A map field is a JSON object: builder_begin_object() while the field is
 * the current one opens the map, each name is the key of an entry, whose
 * value is the value that follows, and builder_end_object() closes the map. */

/* --- Values. Each stores into the current field, or appends to it if it is
 * repeated, converting what the JSON has to the type of the field. ---------- */

/* null: the field stays unset (an error in an array). */
BuilderResult builder_set_null(Builder *b);

/* true or false. */
BuilderResult builder_set_bool(Builder *b, bool v);

/* The text of a number, as it is in the JSON (in pieces, `starting` and
 * `done` as for names). For an integer or enum field: an integer, or a number
 * that is one in value (1e3, 2.0), checked for range; for float and double any
 * number. A whole number is parsed where it is, without a copy; one in pieces is
 * collected in the builder's temporary pad. Errors: TYPE, RANGE, UNKNOWN_ENUM
 * (a closed enum). */
BuilderResult builder_append_number(Builder *b, const char *bytes, size_t len,
				    bool starting, bool done);

/* A number that the lexer has already read, whole and in the buffer: the value
 * of its digits as the lexer saw them go by, so that the builder need not look at
 * them again. `bytes` is the text, as for builder_append_number(). */
typedef struct {
	uint64_t w;		/* the digits, without the point, as an integer (if usable) */
	int32_t e10;		/* the exponent of 10 to scale w by (point and exponent) */
	uint8_t neg;		/* there is a '-' */
	uint8_t is_integer;	/* no point and no exponent */
	uint8_t usable;		/* w is exact: at most 19 digits */
} BuilderNumber;

/* The same as builder_append_number(b, bytes, len, true, true), and faster for
 * an element of an array of integers or doubles. */
BuilderResult builder_append_number_scanned(Builder *b, const char *bytes, size_t len,
					    const BuilderNumber *n);

/* The contents of a string, between the quotes, as they are in the JSON:
 * escapes not decoded, in any pieces. The builder keeps the pieces at the end
 * of the string pad of the level, and at `done`:
 *
 *   decodes the escapes (\n \" \uD83D\uDE00... in place: the result is never
 *   longer), and then, by the type of the field,
 *   - string:  checks UTF-8 (if the field asks) and that there is no NUL;
 *   - bytes:   decodes the base64 in place (standard or URL-safe alphabet,
 *              padded or not), and gives back the space it saved;
 *   - integer, float, double: the text is a number ("12345678901234567890",
 *              "1e3", "NaN", "Infinity", "-Infinity"): it is parsed, and the
 *              string is dropped from the pad;
 *   - enum:    the name is looked up (then dropped);
 *   - bool:    "true" or "false", as a map key only.
 *
 * `sflags` are ::BSTR_ESCAPED, as `escaped` is for a name: whether the whole string
 * has a backslash, so that the builder need not look, and so that a control
 * character, which the lexer does not let through, can come only from an escape;
 * and ::BSTR_ASCII, a promise that every byte of the string, all of it, is below
 * 0x80, which lets the builder skip the UTF-8 check of a string field (a string
 * with no backslash costs one copy into the pad and, for a string field, that
 * check). Like `escaped`, both matter only with `done`; without BSTR_ASCII the
 * string is checked as before. The promise is about the text as it is written,
 * escapes included (\u00e9 is ASCII text): what the escapes make is valid
 * UTF-8, so they do not take it back.
 *
 * Whatever becomes of it, the string is the last thing in the pad, so that
 * dropping or shrinking it is just moving the end of the pad. */
enum {
	BSTR_ESCAPED = 1,	/* the string has a backslash */
	BSTR_ASCII = 2		/* every byte of the string is below 0x80 */
};
BuilderResult builder_append_string(Builder *b, const char *bytes, size_t len,
				    bool starting, bool done, unsigned sflags);

/* --- Statistics (for the tests) ------------------------------------------ */

/* How many times a pad has had to move. */
size_t builder_n_moves(const Builder *b);

#endif
