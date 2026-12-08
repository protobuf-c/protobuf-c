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
 * The compact and pretty printers: the layout goes into the text as the walk
 * produces it, with no look at what comes next. They have no state of their
 * own (the walk keeps the depth), so there is one object of them to a call,
 * and it lives on the caller's stack.
 */

#include "protobuf-c-json-printer-internal.h"

/* ---- compact: no white space ---- */

static void
compact_open(Out *o, char c)
{
	out_put(o, c);
}

static void
compact_item(Out *o, int first)
{
	if (!first)
		out_put(o, ',');
}

static void
compact_close(Out *o, int first, char c)
{
	(void) first;
	out_put(o, c);
}

static void
compact_name_end(Out *o)
{
	out_put(o, ':');
}

/* ---- pretty: two spaces to a level, a line to a member ---- */

static void
newline_indent(Out *o)
{
	unsigned i;

	out_put(o, '\n');
	for (i = 0; i < o->depth; i++) {
		out_put(o, ' ');
		out_put(o, ' ');
	}
}

static void
pretty_item(Out *o, int first)
{
	if (!first)
		out_put(o, ',');
	newline_indent(o);
}

static void
pretty_close(Out *o, int first, char c)
{
	if (!first)
		newline_indent(o);
	out_put(o, c);
}

static void
pretty_name_end(Out *o)
{
	out_put(o, ':');
	out_put(o, ' ');
}

/* ---- colored, compact or pretty ---- */

static void
color_open(Out *o, char c)
{
	out_punct(o, o->w->options.colors, c);
}

static void
color_item(Out *o, int first)
{
	if (!first)
		out_punct(o, o->w->options.colors, ',');
	if (o->w->options.format == PROTOBUF_C_JSON_PRINT_FORMAT_PRETTY)
		newline_indent(o);
}

static void
color_close(Out *o, int first, char c)
{
	if (!first && o->w->options.format == PROTOBUF_C_JSON_PRINT_FORMAT_PRETTY)
		newline_indent(o);
	out_punct(o, o->w->options.colors, c);
}

static void
color_tok_begin(Out *o, TokKind kind)
{
	const char *color = json_color(o->w->options.colors, kind);

	((JsonStreamPrinter *) o->w)->colored = color != NULL;
	if (color != NULL)
		out_str(o, color);
}

static void
color_tok_end(Out *o, TokKind kind)
{
	(void) kind;
	if (((JsonStreamPrinter *) o->w)->colored)
		out_str(o, o->w->options.colors->reset);
}

static void
color_name_end(Out *o)
{
	color_tok_end(o, TOK_NAME);
	out_punct(o, o->w->options.colors, ':');
	if (o->w->options.format == PROTOBUF_C_JSON_PRINT_FORMAT_PRETTY)
		out_put(o, ' ');
}

/* ---- the object ---- */

static int
stream_print(JsonPrinter *w, const ProtobufCMessage *message, ProtobufCBuffer *buffer)
{
	Out o;
	int ok;

	json_out_init(&o, w, buffer);
	ok = json_print_walk(&o, message);
	if (ok && (w->options.flags & PROTOBUF_C_JSON_PRINT_NEWLINE))
		out_put(&o, '\n');
	json_out_flush(&o);
	if (w->options.flags & PROTOBUF_C_JSON_PRINT_SECURE)
		json_print_wipe(o.buf, sizeof o.buf);
	return ok;
}

static void
stream_destroy(JsonPrinter *w)
{
	(void) w;		/* nothing was allocated; the output went to the caller's buffer */
}

void
json_stream_printer_init(JsonStreamPrinter *s, const ProtobufCJsonPrintOptions *options)
{
	JsonPrinter *w = &s->base;

	memset(s, 0, sizeof *s);
	w->options = *options;
	w->print = stream_print;
	w->destroy = stream_destroy;
	if (options->colors != NULL) {
		w->open = color_open;
		w->item = color_item;
		w->close = color_close;
		w->name_end = color_name_end;
		w->tok_begin = color_tok_begin;
		w->tok_end = color_tok_end;
	} else if (options->format == PROTOBUF_C_JSON_PRINT_FORMAT_PRETTY) {
		w->open = compact_open;
		w->item = pretty_item;
		w->close = pretty_close;
		w->name_end = pretty_name_end;
	} else {
		w->open = compact_open;
		w->item = compact_item;
		w->close = compact_close;
		w->name_end = compact_name_end;
	}
}
