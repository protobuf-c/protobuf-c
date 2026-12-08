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
 * The JSON printer's parts (not installed).
 *
 * A printer is an object (JsonPrinter) with print() and destroy(), made for
 * the format in the options. What they share is the walk over a message,
 * which knows the JSON of the protobuf types (names, well-known types, base64,
 * number and string text) and none of the layout: it calls the printer's hooks
 * where a layout matters (a container opens or closes, a member begins, a
 * name ends) and where a token (a name or a value) begins and ends. The
 * compact and pretty printers (protobuf-c-json-printer-stream.c) put the
 * layout in the text as it goes; the fractured printer
 * (protobuf-c-json-printer-fractured.c) keeps the tokens and decides the
 * layout when it has them all.
 */

#ifndef PROTOBUF_C_JSON_PRINT_INTERNAL_H
#define PROTOBUF_C_JSON_PRINT_INTERNAL_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <protobuf-c/protobuf-c.h>
#include "protobuf-c-json.h"

/* The kinds of token: what a value is, for layouts that care. */
typedef enum {
	TOK_NUMBER,
	TOK_STRING,
	TOK_BOOL,
	TOK_NULL,
	TOK_ENUM,		/* the name of an enum value */
	TOK_NAME		/* a member name or map key: ends with name_end() */
} TokKind;

typedef struct JsonPrinter JsonPrinter;

/* Where the walk writes its text: a staging buffer in front of a ProtobufCBuffer. */
typedef struct {
	ProtobufCBuffer *buffer;
	JsonPrinter *w;
	unsigned flags;			/* ProtobufCJsonPrintFlag */
	unsigned depth;			/* of the containers that are open */
	ProtobufCJsonResolveFn resolve;
	void *resolve_data;
	size_t total;			/* bytes that were passed to the buffer */
	size_t n;			/* bytes in buf */
	char buf[512];
} Out;

struct JsonPrinter {
	/* Write the message to `buffer`; false if it cannot be written. */
	int (*print)(JsonPrinter *w, const ProtobufCMessage *message, ProtobufCBuffer *buffer);
	/* Free the printer, and wipe it if it was secure. */
	void (*destroy)(JsonPrinter *w);

	/* The hooks of the walk (see above). `first` is true for the first
	 * member or element of the container. open() is called before the
	 * depth of `o` grows, close() after it shrinks. */
	void (*open)(Out *o, char c);
	void (*item)(Out *o, int first);
	void (*close)(Out *o, int first, char c);
	/* the name that was begun by tok_begin() is complete: the colon follows */
	void (*name_end)(Out *o);
	/* optional (NULL if the printer does not want them): a token begins; a
	 * value token ends */
	void (*tok_begin)(Out *o, TokKind kind);
	void (*tok_end)(Out *o, TokKind kind);

	ProtobufCJsonPrintOptions options;	/* a copy */
};

/* ---- the text ---- */

void json_out_init(Out *o, JsonPrinter *w, ProtobufCBuffer *buffer);
void json_out_flush(Out *o);
void json_out_write_slow(Out *o, const char *s, size_t n);

/* The position, in the text of the whole output, of the next byte. */
static inline size_t
out_pos(const Out *o)
{
	return o->total + o->n;
}

static inline void
out_put(Out *o, char c)
{
	if (o->n == sizeof o->buf)
		json_out_flush(o);
	o->buf[o->n++] = c;
}

static inline void
out_write(Out *o, const char *s, size_t n)
{
	if (n <= sizeof o->buf - o->n) {
		memcpy(o->buf + o->n, s, n);
		o->n += n;
		return;
	}
	json_out_write_slow(o, s, n);
}

static inline void
out_str(Out *o, const char *s)
{
	out_write(o, s, strlen(s));
}

/* The color of a kind of token, or NULL. */
static inline const char *
json_color(const ProtobufCJsonColors *c, TokKind kind)
{
	switch (kind) {
	case TOK_NUMBER: return c->number;
	case TOK_STRING: return c->string;
	case TOK_BOOL: return c->boolean;
	case TOK_NULL: return c->null;
	case TOK_ENUM: return c->enum_name;
	case TOK_NAME: return c->name;
	}
	return NULL;
}

/* A punctuation character, in its color if there is one. */
static inline void
out_punct(Out *o, const ProtobufCJsonColors *c, char ch)
{
	if (c != NULL && c->punctuation != NULL) {
		out_str(o, c->punctuation);
		out_put(o, ch);
		out_str(o, c->reset);
	} else {
		out_put(o, ch);
	}
}

/* Walk the message, calling the hooks of o->w. False if it cannot be written
 * (see protobuf_c_json_print()). */
int json_print_walk(Out *o, const ProtobufCMessage *message);

/* Zero memory so that the compiler cannot drop the stores. */
void json_print_wipe(void *p, size_t n);

/* The compact or pretty printer. */
typedef struct {
	JsonPrinter base;
	int colored;		/* the open token began with a color, which its end must reset */
} JsonStreamPrinter;

/* The printers. The streaming one (compact or pretty) has no state of its own,
 * so it is set up in place; the others are allocated, and returned NULL if
 * memory runs out. */
void json_stream_printer_init(JsonStreamPrinter *w, const ProtobufCJsonPrintOptions *options);
JsonPrinter *json_fractured_printer_new(const ProtobufCJsonPrintOptions *options);

#endif
