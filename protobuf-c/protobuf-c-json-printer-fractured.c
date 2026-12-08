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
 * The fractured printer: the layout of FracturedJson
 * (https://github.com/j-brooke/FracturedJson, MIT license, Copyright (c) 2025
 * Jesse Brooke), which this file follows closely (its Formatter, TableTemplate
 * and PaddedFormattingTokens), less what a message has no use for: comments,
 * blank lines, and parsing.
 *
 * It needs the whole document before it writes any of it, so it works in
 * three steps:
 *
 *   1. COLLECT. The walk over the message (protobuf-c-json-printer.c) calls the
 *      hooks below, which record the document as an array of events: a type
 *      (a bracket, a name, a colon, a comma, a value) and the text of the
 *      names and values, kept in one block of memory. There is no white space.
 *
 *   2. LAYOUT. The events are read back as a tree of items (an object, an
 *      array, a number, ...), whose lengths are measured, and the layout
 *      decides, for each event, whether it begins a new line and how many
 *      spaces (or tabs) go before it. Everything the layout does is expressed
 *      that way: the indentation of a line, the space after a comma, the
 *      padding that lines up the columns of a table. The events are not
 *      moved or added to; the layout only fills in `on_new_line`, `indent`
 *      and `tabs`.
 *
 *   3. PRINT. The events are written with what the layout decided.
 *
 * Steps 2 and 3 do not depend on where the events came from, so another
 * layout could be made from the same events by replacing step 2.
 *
 * Where this differs from FracturedJson: it may reorder the properties of
 * the objects of a table column to the order of the first row that has them;
 * this printer cannot move events, so a column whose objects disagree about
 * the order of their properties is not laid out as a table of objects.
 * (Messages write their fields in the order of the descriptor, so only the
 * keys of maps can disagree.) Numbers are measured and normalized as the
 * shortest text that reads back as the same double.
 *
 * The layout algorithm is FracturedJson's, used under its license:
 *
 *   MIT License
 *
 *   Copyright (c) 2025 Jesse Brooke
 *
 *   Permission is hereby granted, free of charge, to any person obtaining a
 *   copy of this software and associated documentation files (the
 *   "Software"), to deal in the Software without restriction, including
 *   without limitation the rights to use, copy, modify, merge, publish,
 *   distribute, sublicense, and/or sell copies of the Software, and to
 *   permit persons to whom the Software is furnished to do so, subject to
 *   the following conditions:
 *
 *   The above copyright notice and this permission notice shall be included
 *   in all copies or substantial portions of the Software.
 *
 *   THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
 *   OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 *   MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
 *   IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
 *   CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
 *   TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
 *   SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 */

#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

#include "protobuf-c-json-printer-internal.h"
#include "protobuf-c-text-print-helpers.h"

/* ================================================================== */
/* events */

typedef enum {
	EV_OBJ_OPEN,
	EV_OBJ_CLOSE,
	EV_ARR_OPEN,
	EV_ARR_CLOSE,
	EV_NAME,		/* a quoted member name (the colon after it is the next event) */
	EV_COLON,
	EV_COMMA,
	EV_NUMBER,
	EV_STRING,
	EV_BOOL,
	EV_NULL
} EvType;

/* Where an event's text is, if it has any (names and values: the others are
 * one character that the type gives). */
typedef struct {
	uint32_t off, len;
	uint32_t width;		/* the display width of the text (set by the layout) */
	uint32_t indent;	/* spaces before it (after the tabs, and the indentation, of a new line) */
	uint16_t tabs;		/* tabs before it, on a new line */
	uint8_t type;		/* EvType */
	uint8_t on_new_line : 1;	/* a line ends before it */
	uint8_t is_enum : 1;		/* an EV_STRING that names an enum value */
} Ev;

typedef struct {
	ProtobufCBuffer base;
	char *data;
	size_t len, cap;
	int failed;
} TextBuf;

typedef struct {
	JsonPrinter base;
	TextBuf text;
	Ev *ev;
	size_t n_ev, cap_ev;
	int failed;
	size_t tok_start;
	ProtobufCJsonFracturedOptions fo;
	char *prefix_copy;
} FracturedPrinter;

static void
text_append(ProtobufCBuffer *b, size_t len, const uint8_t *data)
{
	TextBuf *t = (TextBuf *) b;

	if (t->failed || len == 0)
		return;
	if (t->len + len > t->cap) {
		size_t cap = t->cap != 0 ? t->cap : 4096;
		char *nd;

		while (cap < t->len + len)
			cap *= 2;
		nd = realloc(t->data, cap);
		if (nd == NULL) {
			t->failed = 1;
			return;
		}
		t->data = nd;
		t->cap = cap;
	}
	memcpy(t->data + t->len, data, len);
	t->len += len;
}

static void
ev_push(FracturedPrinter *w, EvType type, size_t off, size_t len)
{
	Ev *e;

	if (w->failed)
		return;
	if (w->n_ev == w->cap_ev) {
		size_t cap = w->cap_ev != 0 ? w->cap_ev * 2 : 256;
		Ev *nv = realloc(w->ev, cap * sizeof *nv);

		if (nv == NULL) {
			w->failed = 1;
			return;
		}
		w->ev = nv;
		w->cap_ev = cap;
	}
	e = &w->ev[w->n_ev++];
	memset(e, 0, sizeof *e);
	e->type = (uint8_t) type;
	e->off = (uint32_t) off;
	e->len = (uint32_t) len;
}

/* ---- the hooks ---- */

static void
frac_open(Out *o, char c)
{
	ev_push((FracturedPrinter *) o->w, c == '{' ? EV_OBJ_OPEN : EV_ARR_OPEN, 0, 1);
}

static void
frac_item(Out *o, int first)
{
	if (!first)
		ev_push((FracturedPrinter *) o->w, EV_COMMA, 0, 1);
}

static void
frac_close(Out *o, int first, char c)
{
	(void) first;
	ev_push((FracturedPrinter *) o->w, c == '}' ? EV_OBJ_CLOSE : EV_ARR_CLOSE, 0, 1);
}

static void
frac_tok_begin(Out *o, TokKind kind)
{
	(void) kind;
	((FracturedPrinter *) o->w)->tok_start = out_pos(o);
}

static void
frac_tok_end(Out *o, TokKind kind)
{
	FracturedPrinter *w = (FracturedPrinter *) o->w;

	ev_push(w, kind == TOK_NUMBER ? EV_NUMBER : kind == TOK_STRING || kind == TOK_ENUM ? EV_STRING :
		   kind == TOK_BOOL ? EV_BOOL : EV_NULL, w->tok_start, out_pos(o) - w->tok_start);
	if (kind == TOK_ENUM && !w->failed)
		w->ev[w->n_ev - 1].is_enum = 1;
}

static void
frac_name_end(Out *o)
{
	FracturedPrinter *w = (FracturedPrinter *) o->w;

	ev_push(w, EV_NAME, w->tok_start, out_pos(o) - w->tok_start);
	ev_push(w, EV_COLON, 0, 1);
}

/* ================================================================== */
/* the layout: items */

typedef enum { IT_NULL, IT_BOOL, IT_STRING, IT_NUMBER, IT_OBJECT, IT_ARRAY } ItemType;
typedef enum { PAD_EMPTY, PAD_SIMPLE, PAD_COMPLEX } PadType;
typedef enum { TC_UNKNOWN, TC_SIMPLE, TC_NUMBER, TC_ARRAY, TC_OBJECT, TC_MIXED } ColType;

typedef struct {
	uint8_t type;		/* ItemType */
	int32_t name_ev, ev, close_ev, comma_ev;	/* -1 if there is none */
	int32_t parent;
	int32_t kids_off, n_kids;
	int32_t complexity;
	int32_t name_len, value_len, min_total;
} Item;

/* memory that is all freed at once */
typedef struct Chunk {
	struct Chunk *next;
	size_t used, cap;
	char data[];
} Chunk;

typedef struct Tmpl Tmpl;
struct Tmpl {
	ColType type;
	int32_t row_count;
	int32_t name_len, name_min, max_value_len, max_atomic_len;
	PadType pad_type;
	int32_t composite_value_len, total_len, shorter_than_null;
	bool contains_null;
	int32_t loc_ev;			/* the name event of the property it is for, or -1 */
	Tmpl **kids;
	int32_t n_kids, cap_kids;
	/* numbers */
	ProtobufCJsonNumberAlignment align;
	int32_t max_dig_before, max_dig_after;
};

typedef struct {
	/* the document */
	Ev *ev;
	size_t n_ev;
	const char *text;
	Item *items;
	int32_t n_items;
	int32_t *kids;
	/* the options, resolved */
	ProtobufCJsonFracturedOptions o;
	int comma_len, colon_len, prefix_len;
	bool simple_pad, nested_pad, comma_pad, colon_pad;
	/* the state of the layout: what the next event gets */
	int on_new_line;
	uint32_t pad, tabs;
	int cur_line_len;
	/* memory */
	Chunk *chunks;
	int oom;
	/* number normalizing */
	char *norm;			/* texts that replace numbers; events point into it after the text */
	size_t norm_len, norm_cap;
} Lay;

static void *
arena_alloc(Lay *L, size_t n)
{
	Chunk *c = L->chunks;
	void *p;

	n = (n + 7) & ~(size_t) 7;
	if (c == NULL || c->cap - c->used < n) {
		size_t cap = n > 65536 ? n : 65536;

		c = malloc(sizeof *c + cap);
		if (c == NULL) {
			L->oom = 1;
			return NULL;
		}
		c->next = L->chunks;
		c->used = 0;
		c->cap = cap;
		L->chunks = c;
	}
	p = c->data + c->used;
	c->used += n;
	return p;
}

static void
arena_free(Lay *L)
{
	while (L->chunks != NULL) {
		Chunk *n = L->chunks->next;

		free(L->chunks);
		L->chunks = n;
	}
}

static int32_t
utf8_width(const char *s, size_t n)
{
	size_t i;
	int32_t w = 0;

	for (i = 0; i < n; i++)
		if (((unsigned char) s[i] & 0xc0) != 0x80)
			w++;
	return w;
}

static inline int
pad_flag(const Lay *L, PadType t)
{
	return t == PAD_SIMPLE ? L->simple_pad : t == PAD_COMPLEX ? L->nested_pad : 0;
}

/* the lengths of the opening and closing brackets with their padding */
static inline int
start_len(const Lay *L, PadType t)
{
	return 1 + pad_flag(L, t);
}

static inline PadType
padding_type(const Item *it)
{
	return it->n_kids == 0 ? PAD_EMPTY : it->complexity >= 2 ? PAD_COMPLEX : PAD_SIMPLE;
}

/* Reads the events into items. False if memory runs out. */
static bool
build_items(Lay *L)
{
	int32_t *stack;
	int32_t depth = 0, last_item = -1, pending_name = -1, i;
	size_t k;

	L->items = arena_alloc(L, (L->n_ev + 1) * sizeof *L->items);
	stack = arena_alloc(L, (L->n_ev + 1) * sizeof *stack);
	if (L->items == NULL || stack == NULL)
		return false;
	L->n_items = 0;
	for (k = 0; k < L->n_ev; k++) {
		const Ev *e = &L->ev[k];
		Item *it;

		switch ((EvType) e->type) {
		case EV_NAME:
			pending_name = (int32_t) k;
			continue;
		case EV_COLON:
			continue;
		case EV_COMMA:
			if (last_item >= 0)
				L->items[last_item].comma_ev = (int32_t) k;
			continue;
		case EV_OBJ_CLOSE:
		case EV_ARR_CLOSE:
			if (depth == 0)
				return false;
			last_item = stack[--depth];
			L->items[last_item].close_ev = (int32_t) k;
			continue;
		default:
			break;
		}
		it = &L->items[L->n_items];
		memset(it, 0, sizeof *it);
		it->name_ev = pending_name;
		it->ev = (int32_t) k;
		it->close_ev = it->comma_ev = -1;
		it->parent = depth > 0 ? stack[depth - 1] : -1;
		pending_name = -1;
		switch ((EvType) e->type) {
		case EV_OBJ_OPEN: it->type = IT_OBJECT; break;
		case EV_ARR_OPEN: it->type = IT_ARRAY; break;
		case EV_NUMBER: it->type = IT_NUMBER; break;
		case EV_STRING: it->type = IT_STRING; break;
		case EV_BOOL: it->type = IT_BOOL; break;
		default: it->type = IT_NULL; break;
		}
		if (it->parent >= 0)
			L->items[it->parent].n_kids++;
		if (it->type == IT_OBJECT || it->type == IT_ARRAY)
			stack[depth++] = L->n_items;
		else
			last_item = L->n_items;
		L->n_items++;
	}
	if (depth != 0)
		return false;
	/* the children of each container, in order */
	L->kids = arena_alloc(L, ((size_t) L->n_items + 1) * sizeof *L->kids);
	if (L->kids == NULL)
		return false;
	{
		int32_t off = 0;
		int32_t *fill = stack;		/* (the stack is free again) */

		for (i = 0; i < L->n_items; i++) {
			L->items[i].kids_off = off;
			off += L->items[i].n_kids;
			fill[i] = 0;
		}
		for (i = 0; i < L->n_items; i++) {
			int32_t p = L->items[i].parent;

			if (p >= 0)
				L->kids[L->items[p].kids_off + fill[p]++] = i;
		}
	}
	return true;
}

static inline int32_t
kid(const Lay *L, const Item *it, int32_t i)
{
	return L->kids[it->kids_off + i];
}

/* ComputeItemLengths: widths, complexity, and the least length of each item. */
static void
compute_lengths(Lay *L)
{
	int32_t i;

	for (i = L->n_items - 1; i >= 0; i--) {	/* children come after their parents */
		Item *it = &L->items[i];
		int32_t j;

		if (it->name_ev >= 0) {
			Ev *ne = &L->ev[it->name_ev];

			ne->width = (uint32_t) utf8_width(L->text + ne->off, ne->len);
			it->name_len = (int32_t) ne->width;
		}
		if (it->type == IT_OBJECT || it->type == IT_ARRAY) {
			int32_t sum = 0, maxc = -1;
			PadType pt;

			for (j = 0; j < it->n_kids; j++) {
				const Item *c = &L->items[kid(L, it, j)];

				sum += c->min_total;
				if (c->complexity > maxc)
					maxc = c->complexity;
			}
			it->complexity = it->n_kids == 0 ? 0 : 1 + maxc;
			pt = padding_type(it);
			it->value_len = 2 * start_len(L, pt) + sum +
					(it->n_kids > 1 ? L->comma_len * (it->n_kids - 1) : 0);
		} else {
			Ev *e = &L->ev[it->ev];

			e->width = it->type == IT_STRING ? (uint32_t) utf8_width(L->text + e->off, e->len) : e->len;
			it->value_len = (int32_t) e->width;
			it->complexity = 0;
		}
		it->min_total = (it->name_len > 0 ? it->name_len + L->colon_len : 0) + it->value_len;
	}
}

/* ================================================================== */
/* the layout: what the events get */

/* The next event is `i`: it gets the line break and the spaces that are waiting. */
static void
place(Lay *L, int32_t i)
{
	Ev *e = &L->ev[i];

	e->on_new_line = (uint8_t) L->on_new_line;
	e->indent = L->pad;
	e->tabs = (uint16_t) L->tabs;
	L->on_new_line = 0;
	L->pad = 0;
	L->tabs = 0;
}

static inline void
spaces(Lay *L, int n)
{
	if (n > 0)
		L->pad += (uint32_t) n;
}

static void
end_line(Lay *L)
{
	L->on_new_line = 1;
	L->pad = 0;
	L->tabs = 0;
}

static void
start_line(Lay *L, int depth)
{
	if (L->o.flags & PROTOBUF_C_JSON_FRACTURED_USE_TAB_TO_INDENT)
		L->tabs = (uint32_t) depth;
	else
		L->pad = (uint32_t) (L->o.indent_spaces * depth);
}

static int
line_prefix_width(const Lay *L, int depth)
{
	return L->prefix_len + L->o.indent_spaces * depth;
}

static int
available_line_space(const Lay *L, int depth)
{
	return L->o.max_total_line_length - line_prefix_width(L, depth);
}

static void
emit_open(Lay *L, const Item *it, PadType pt)
{
	place(L, it->ev);
	spaces(L, pad_flag(L, pt));
}

static void
emit_close(Lay *L, const Item *it, PadType pt)
{
	spaces(L, pad_flag(L, pt));
	place(L, it->close_ev);
}

/* the comma after `it`, a dummy comma (spaces), or nothing */
enum { COMMA_NONE, COMMA_REAL, COMMA_DUMMY };

static void
emit_comma_mode(Lay *L, const Item *it, int mode)
{
	if (mode == COMMA_REAL && it->comma_ev >= 0) {
		place(L, it->comma_ev);
		spaces(L, L->comma_pad);
	} else if (mode == COMMA_DUMMY) {
		spaces(L, L->comma_len);
	}
}

/* ---- table templates ---- */

static Tmpl *
tmpl_new(Lay *L, ProtobufCJsonNumberAlignment align)
{
	Tmpl *t = arena_alloc(L, sizeof *t);

	if (t == NULL)
		return NULL;
	memset(t, 0, sizeof *t);
	t->type = TC_UNKNOWN;
	t->name_min = INT_MAX;
	t->pad_type = PAD_SIMPLE;
	t->loc_ev = -1;
	t->align = align;
	return t;
}

static bool
tmpl_add_kid(Lay *L, Tmpl *t, Tmpl *k)
{
	if (t->n_kids == t->cap_kids) {
		int32_t cap = t->cap_kids != 0 ? t->cap_kids * 2 : 4;
		Tmpl **nk = arena_alloc(L, (size_t) cap * sizeof *nk);

		if (nk == NULL)
			return false;
		if (t->n_kids > 0)
			memcpy(nk, t->kids, (size_t) t->n_kids * sizeof *nk);
		t->kids = nk;
		t->cap_kids = cap;
	}
	t->kids[t->n_kids++] = k;
	return true;
}

static bool
same_name(const Lay *L, int32_t a, int32_t b)
{
	const Ev *x = &L->ev[a], *y = &L->ev[b];

	return x->len == y->len && memcmp(L->text + x->off, L->text + y->off, x->len) == 0;
}

/* The text of a number event, or the text of the number it was normalized to. */
static inline const char *
ev_text(const Lay *L, const Ev *e)
{
	return (e->off & 0x80000000u) ? L->norm + (e->off & 0x7fffffffu) : L->text + e->off;
}

static void
measure_row_segment(Lay *L, Tmpl *t, const Item *seg, bool recursive)
{
	ColType rt;
	const Ev *se = &L->ev[seg->ev];

	switch ((ItemType) seg->type) {
	case IT_NULL: rt = TC_UNKNOWN; break;
	case IT_NUMBER: rt = TC_NUMBER; break;
	case IT_ARRAY: rt = TC_ARRAY; break;
	case IT_OBJECT: rt = TC_OBJECT; break;
	default: rt = TC_SIMPLE; break;
	}
	if (t->type == TC_UNKNOWN)
		t->type = rt;
	else if (rt != TC_UNKNOWN && t->type != rt)
		t->type = TC_MIXED;

	if (seg->type == IT_NULL) {
		if (t->max_dig_before < 4)
			t->max_dig_before = 4;
		t->contains_null = true;
	}
	t->row_count++;
	if (seg->name_len > t->name_len)
		t->name_len = seg->name_len;
	if (seg->name_len < t->name_min)
		t->name_min = seg->name_len;
	if (seg->value_len > t->max_value_len)
		t->max_value_len = seg->value_len;
	if (seg->type != IT_ARRAY && seg->type != IT_OBJECT && seg->value_len > t->max_atomic_len)
		t->max_atomic_len = seg->value_len;
	if (seg->complexity >= 2)
		t->pad_type = PAD_COMPLEX;

	if (seg->type == IT_NULL)
		return;

	if (t->type == TC_ARRAY && recursive) {
		int32_t i;

		for (i = 0; i < seg->n_kids; i++) {
			if (t->n_kids <= i) {
				Tmpl *k = tmpl_new(L, t->align);

				if (k == NULL || !tmpl_add_kid(L, t, k))
					return;
			}
			measure_row_segment(L, t->kids[i], &L->items[kid(L, seg, i)], true);
		}
	} else if (t->type == TC_OBJECT && recursive) {
		int32_t i, j, last = -1;

		/* the same name twice cannot be a column */
		for (i = 0; i < seg->n_kids; i++)
			for (j = 0; j < i; j++)
				if (same_name(L, L->items[kid(L, seg, i)].name_ev, L->items[kid(L, seg, j)].name_ev)) {
					t->type = TC_SIMPLE;
					return;
				}
		for (i = 0; i < seg->n_kids; i++) {
			const Item *c = &L->items[kid(L, seg, i)];
			Tmpl *sub = NULL;
			int32_t idx;

			for (idx = 0; idx < t->n_kids; idx++)
				if (same_name(L, t->kids[idx]->loc_ev, c->name_ev)) {
					sub = t->kids[idx];
					break;
				}
			if (sub == NULL) {
				sub = tmpl_new(L, t->align);
				if (sub == NULL)
					return;
				sub->loc_ev = c->name_ev;
				if (!tmpl_add_kid(L, t, sub))
					return;
				idx = t->n_kids - 1;
			}
			if (idx < last) {		/* the properties are in another order than the column's */
				t->type = TC_SIMPLE;
				return;
			}
			last = idx;
			measure_row_segment(L, sub, c, true);
		}
	}

	if (t->type != TC_NUMBER || t->align == PROTOBUF_C_JSON_NUMBER_ALIGN_LEFT ||
	    t->align == PROTOBUF_C_JSON_NUMBER_ALIGN_RIGHT)
		return;
	{
		const char *s = ev_text(L, se);
		size_t n = se->len, idx;
		char norm[PROTOBUF_C_TEXT_FLOAT_SIZE];

		if (t->align == PROTOBUF_C_JSON_NUMBER_ALIGN_NORMALIZE) {
			char tmp[64];
			double v;
			bool zero_text = true, can;
			size_t k;

			if (n >= sizeof tmp) {
				t->align = PROTOBUF_C_JSON_NUMBER_ALIGN_LEFT;
				return;
			}
			memcpy(tmp, s, n);
			tmp[n] = '\0';
			v = strtod(tmp, NULL);
			can = !isnan(v) && !isinf(v);
			if (can) {
				size_t nn = protobuf_c_text_print_double(norm, v);

				norm[nn] = '\0';
				can = nn <= 16 && strchr(norm, 'e') == NULL && strchr(norm, 'E') == NULL;
				n = nn;
				s = norm;
			}
			for (k = 0; k < se->len && can; k++)	/* "-?[0.]+([eE].*)?": a zero, and not a number too small */
				if (tmp[k] != '-' && tmp[k] != '0' && tmp[k] != '.') {
					zero_text = tmp[k] == 'e' || tmp[k] == 'E';
					break;
				}
			if (can && v == 0.0 && !zero_text)
				can = false;
			if (!can) {
				t->align = PROTOBUF_C_JSON_NUMBER_ALIGN_LEFT;
				return;
			}
		}
		for (idx = 0; idx < n; idx++)
			if (s[idx] == '.' || s[idx] == 'e' || s[idx] == 'E')
				break;
		{
			int32_t before = (int32_t) idx;			/* idx == n without a dot */
			int32_t after = idx < n ? (int32_t) (n - idx - 1) : 0;

			if (before > t->max_dig_before)
				t->max_dig_before = before;
			if (after > t->max_dig_after)
				t->max_dig_after = after;
		}
	}
}

static int32_t
number_field_width(const Tmpl *t)
{
	if (t->align == PROTOBUF_C_JSON_NUMBER_ALIGN_NORMALIZE || t->align == PROTOBUF_C_JSON_NUMBER_ALIGN_DECIMAL)
		return t->max_dig_before + (t->max_dig_after > 0 ? 1 : 0) + t->max_dig_after;
	return t->max_value_len;
}

static void
prune_and_recompute(Lay *L, Tmpl *t, int max_complexity)
{
	int32_t i;

	if (max_complexity <= 0 || (t->type != TC_ARRAY && t->type != TC_OBJECT) || t->row_count < 2)
		t->n_kids = 0;
	for (i = 0; i < t->n_kids; i++)
		prune_and_recompute(L, t->kids[i], max_complexity - 1);

	if (t->type == TC_NUMBER) {
		t->composite_value_len = number_field_width(t);
	} else if (t->n_kids > 0) {
		int32_t sum = 0;

		for (i = 0; i < t->n_kids; i++)
			sum += t->kids[i]->total_len;
		t->composite_value_len = sum + (t->n_kids > 1 ? L->comma_len * (t->n_kids - 1) : 0) +
					 2 * start_len(L, t->pad_type);
		if (t->contains_null && t->composite_value_len < 4) {
			t->shorter_than_null = 4 - t->composite_value_len;
			t->composite_value_len = 4;
		}
	} else {
		t->composite_value_len = t->max_value_len;
	}
	t->total_len = (t->name_len > 0 ? t->name_len + L->colon_len : 0) + t->composite_value_len;
}

static void
measure_table_root(Lay *L, Tmpl *t, const Item *root, bool recursive, int32_t start, int32_t count)
{
	int32_t i;

	for (i = 0; i < count; i++)
		measure_row_segment(L, t, &L->items[kid(L, root, i + start)], recursive);
	prune_and_recompute(L, t, INT_MAX);
}

static int
template_complexity(const Tmpl *t)
{
	int32_t i;
	int m = -1;

	if (t->n_kids == 0)
		return 0;
	for (i = 0; i < t->n_kids; i++) {
		int c = template_complexity(t->kids[i]);

		if (c > m)
			m = c;
	}
	return 1 + m;
}

static bool
try_to_fit(Lay *L, Tmpl *t, int max_length)
{
	int complexity = template_complexity(t);

	for (;;) {
		if (t->total_len <= max_length)
			return true;
		if (complexity <= 0)
			return false;
		complexity--;
		prune_and_recompute(L, t, complexity);
	}
}

static int
atomic_item_size(const Lay *L, const Tmpl *t)
{
	return t->name_len + L->colon_len + t->max_atomic_len + L->comma_len;
}

/* ---- writing items ---- */

static void format_item(Lay *L, const Item *it, int depth, bool comma, Tmpl *ptmpl);

/* The name and colon of an item, padded to the column if there is a template. */
static void
write_name_part(Lay *L, const Item *it, const Tmpl *tmpl)
{
	if (tmpl != NULL) {
		if (tmpl->name_len > 0) {
			int padw = tmpl->name_len - it->name_len;
			bool before = (L->o.flags & PROTOBUF_C_JSON_FRACTURED_COLON_BEFORE_PADDING) != 0;

			if (it->name_ev >= 0)
				place(L, it->name_ev);
			if (before) {
				if (it->name_ev >= 0)
					place(L, it->name_ev + 1);
				spaces(L, L->colon_pad);
				spaces(L, padw);
			} else {
				spaces(L, padw);
				if (it->name_ev >= 0)
					place(L, it->name_ev + 1);
				spaces(L, L->colon_pad);
			}
		}
	} else if (it->name_len > 0) {
		place(L, it->name_ev);
		place(L, it->name_ev + 1);
		spaces(L, L->colon_pad);
	}
}

static int
name_part_length(const Lay *L, const Item *it, const Tmpl *tmpl)
{
	if (tmpl != NULL)
		return tmpl->name_len > 0 ? tmpl->name_len + L->colon_len : 0;
	return it->name_len > 0 ? it->name_len + L->colon_len : 0;
}

static void
standard_format_end(Lay *L, const Item *it, bool comma)
{
	if (comma)
		emit_comma_mode(L, it, COMMA_REAL);
}

static void inline_element(Lay *L, const Item *it, bool comma, const Tmpl *ptmpl);

static void
inline_element_raw(Lay *L, const Item *it)
{
	if (it->type == IT_ARRAY || it->type == IT_OBJECT) {
		PadType pt = padding_type(it);
		int32_t i;

		emit_open(L, it, pt);
		for (i = 0; i < it->n_kids; i++)
			inline_element(L, &L->items[kid(L, it, i)], i < it->n_kids - 1, NULL);
		emit_close(L, it, pt);
	} else {
		place(L, it->ev);
	}
}

static void
inline_element(Lay *L, const Item *it, bool comma, const Tmpl *ptmpl)
{
	write_name_part(L, it, ptmpl);
	inline_element_raw(L, it);
	standard_format_end(L, it, comma);
}

static void
set_line_length_after_inline(Lay *L, const Item *it, int depth, bool comma, const Tmpl *ptmpl)
{
	L->cur_line_len = line_prefix_width(L, depth) + name_part_length(L, it, ptmpl) + it->value_len +
			  (comma ? L->comma_len : 0);
}

/* ---- tables ---- */

static void inline_table_row_segment(Lay *L, Tmpl *t, const Item *it, bool comma, bool whole_row);

static void
inline_or_pad_segment(Lay *L, Tmpl *sub, const Item *sub_item, bool last_in_container, bool last_in_template)
{
	if (sub_item != NULL) {
		inline_table_row_segment(L, sub, sub_item, !last_in_container, false);
		if (last_in_container && !last_in_template)
			spaces(L, L->comma_len);
	} else {
		spaces(L, sub->total_len);
		if (!last_in_template)
			spaces(L, L->comma_len);
	}
}

static void
inline_table_raw_array(Lay *L, Tmpl *t, const Item *it)
{
	int32_t i;

	emit_open(L, it, t->pad_type);
	for (i = 0; i < t->n_kids; i++) {
		bool last_in_template = i == t->n_kids - 1, last_in_array = i == it->n_kids - 1;
		const Item *sub = i < it->n_kids ? &L->items[kid(L, it, i)] : NULL;

		inline_or_pad_segment(L, t->kids[i], sub, last_in_array, last_in_template);
	}
	emit_close(L, it, t->pad_type);
}

static void
inline_table_raw_object(Lay *L, Tmpl *t, const Item *it)
{
	int32_t i, last_non_null = -1;
	const Item **match = NULL;

	if (t->n_kids > 0) {
		match = arena_alloc(L, (size_t) t->n_kids * sizeof *match);
		if (match == NULL)
			return;
	}
	for (i = 0; i < t->n_kids; i++) {
		int32_t j;

		match[i] = NULL;
		for (j = 0; j < it->n_kids; j++) {
			const Item *c = &L->items[kid(L, it, j)];

			if (same_name(L, c->name_ev, t->kids[i]->loc_ev)) {
				match[i] = c;
				break;
			}
		}
		if (match[i] != NULL)
			last_non_null = i;
	}
	emit_open(L, it, t->pad_type);
	for (i = 0; i < t->n_kids; i++)
		inline_or_pad_segment(L, t->kids[i], match[i], i == last_non_null, i == t->n_kids - 1);
	emit_close(L, it, t->pad_type);
}

/* A number of a column of numbers: padded or reformatted as the column says. */
static void
format_number(Lay *L, Tmpl *t, const Item *it, int comma_mode)
{
	Ev *e = &L->ev[it->ev];
	const char *s = ev_text(L, e);
	size_t idx;

	if (t->align == PROTOBUF_C_JSON_NUMBER_ALIGN_LEFT) {
		place(L, it->ev);
		emit_comma_mode(L, it, comma_mode);
		spaces(L, t->max_value_len - it->value_len);
		return;
	}
	if (t->align == PROTOBUF_C_JSON_NUMBER_ALIGN_RIGHT) {
		spaces(L, t->max_value_len - it->value_len);
		place(L, it->ev);
		emit_comma_mode(L, it, comma_mode);
		return;
	}
	if (it->type == IT_NULL) {
		spaces(L, t->max_dig_before - it->value_len);
		place(L, it->ev);
		emit_comma_mode(L, it, comma_mode);
		spaces(L, t->composite_value_len - t->max_dig_before);
		return;
	}
	if (t->align == PROTOBUF_C_JSON_NUMBER_ALIGN_NORMALIZE) {
		char buf[400], tmp[64];
		int n;
		double v;

		memcpy(tmp, s, e->len < sizeof tmp - 1 ? e->len : sizeof tmp - 1);
		tmp[e->len < sizeof tmp - 1 ? e->len : sizeof tmp - 1] = '\0';
		v = strtod(tmp, NULL);
		n = snprintf(buf, sizeof buf, "%.*f", t->max_dig_after, v);
		if (n < 0 || (size_t) n >= sizeof buf)
			n = 0;
		/* the new text goes after the document's, where the event now points */
		if (L->norm_len + (size_t) n > L->norm_cap) {
			size_t cap = L->norm_cap != 0 ? L->norm_cap : 1024;
			char *nn;

			while (cap < L->norm_len + (size_t) n)
				cap *= 2;
			nn = realloc(L->norm, cap);
			if (nn == NULL) {
				L->oom = 1;
				return;
			}
			L->norm = nn;
			L->norm_cap = cap;
		}
		memcpy(L->norm + L->norm_len, buf, (size_t) n);
		e->off = (uint32_t) L->norm_len | 0x80000000u;	/* in the normalized texts */
		e->len = (uint32_t) n;
		L->norm_len += (size_t) n;
		spaces(L, t->composite_value_len - n);
		place(L, it->ev);
		emit_comma_mode(L, it, comma_mode);
		return;
	}
	for (idx = 0; idx < e->len; idx++)
		if (s[idx] == '.' || s[idx] == 'e' || s[idx] == 'E')
			break;
	{
		int left, right;

		if (idx > 0 && idx < e->len) {
			left = t->max_dig_before - (int) idx;
			right = t->composite_value_len - left - it->value_len;
		} else {
			left = t->max_dig_before - it->value_len;
			right = t->composite_value_len - t->max_dig_before;
		}
		spaces(L, left);
		place(L, it->ev);
		emit_comma_mode(L, it, comma_mode);
		spaces(L, right);
	}
}

static void
inline_table_value(Lay *L, Tmpl *t, const Item *it, bool comma_before, int comma_mode)
{
	if (t->n_kids > 0 && it->type != IT_NULL) {
		if (t->type == TC_ARRAY)
			inline_table_raw_array(L, t, it);
		else
			inline_table_raw_object(L, t, it);
		if (comma_before)
			emit_comma_mode(L, it, comma_mode);
		if (t->shorter_than_null > 0)
			spaces(L, t->shorter_than_null);
	} else if (t->type == TC_NUMBER) {
		format_number(L, t, it, comma_before ? comma_mode : COMMA_NONE);
	} else {
		inline_element_raw(L, it);
		if (comma_before)
			emit_comma_mode(L, it, comma_mode);
		spaces(L, t->composite_value_len - it->value_len);
	}
}

static void
inline_table_row_segment(Lay *L, Tmpl *t, const Item *it, bool comma, bool whole_row)
{
	bool before = L->o.table_comma_placement == PROTOBUF_C_JSON_COMMA_BEFORE_PADDING ||
		      (L->o.table_comma_placement == PROTOBUF_C_JSON_COMMA_BEFORE_PADDING_EXCEPT_NUMBERS &&
		       t->type != TC_NUMBER);
	int mode = comma ? COMMA_REAL : whole_row ? COMMA_DUMMY : COMMA_NONE;

	write_name_part(L, it, t);
	inline_table_value(L, t, it, before, mode);
	if (!before)
		emit_comma_mode(L, it, mode);
}

/* ---- containers ---- */

static void
write_non_inline_opening_bracket(Lay *L, const Item *it, int depth, const Tmpl *tmpl)
{
	PadType pt = padding_type(it);
	int pad_len = L->o.indent_spaces - name_part_length(L, it, tmpl) - start_len(L, pt);
	bool can_collapse = (L->o.flags & PROTOBUF_C_JSON_FRACTURED_COLLAPSE_OPENING_BRACKETS) &&
			    !(L->o.flags & PROTOBUF_C_JSON_FRACTURED_USE_TAB_TO_INDENT) && pad_len >= 0;

	if (can_collapse) {
		emit_open(L, it, pt);
		spaces(L, pad_len);
		return;
	}
	emit_open(L, it, PAD_EMPTY);
	end_line(L);
	start_line(L, depth);
}

static void
write_non_inline_close_bracket(Lay *L, const Item *it, int depth, bool comma)
{
	PadType pt = padding_type(it);

	if (!(L->o.flags & PROTOBUF_C_JSON_FRACTURED_COLLAPSE_CLOSING_BRACKETS) || it->n_kids == 0 ||
	    L->cur_line_len + start_len(L, pt) + (comma ? L->comma_len : 0) > L->o.max_total_line_length) {
		end_line(L);
		start_line(L, depth);
		emit_close(L, it, PAD_EMPTY);
		L->cur_line_len = line_prefix_width(L, depth) + 1;
		return;
	}
	emit_close(L, it, pt);
	L->cur_line_len += start_len(L, pt);
}

static bool
format_container_inline(Lay *L, const Item *it, int depth, bool comma, const Tmpl *ptmpl)
{
	int len = name_part_length(L, it, ptmpl) + it->value_len + (comma ? L->comma_len : 0);

	if (it->complexity > L->o.max_inline_complexity || len > available_line_space(L, depth))
		return false;
	inline_element(L, it, comma, ptmpl);
	set_line_length_after_inline(L, it, depth, comma, ptmpl);
	return true;
}

static bool
format_container_compact_multiline(Lay *L, const Item *it, int depth, bool comma, Tmpl *tmpl,
				   const Tmpl *ptmpl)
{
	bool use_table;
	int likely, avg, avail, remaining = -1;
	int32_t i;

	if (it->type != IT_ARRAY || it->n_kids == 0 || it->n_kids < L->o.min_compact_array_row_items ||
	    it->complexity > L->o.max_compact_array_complexity)
		return false;
	use_table = tmpl->type != TC_UNKNOWN && tmpl->type != TC_MIXED;
	likely = available_line_space(L, depth + 1);
	{
		int sum = 0;

		for (i = 0; i < it->n_kids; i++)
			sum += L->items[kid(L, it, i)].min_total;
		avg = L->comma_len + (use_table ? tmpl->total_len : sum / it->n_kids);
	}
	if (avg * L->o.min_compact_array_row_items > likely)
		return false;

	write_name_part(L, it, ptmpl);
	write_non_inline_opening_bracket(L, it, depth + 1, ptmpl);
	avail = available_line_space(L, depth + 1);
	for (i = 0; i < it->n_kids; i++) {
		const Item *c = &L->items[kid(L, it, i)];
		bool needs_comma = i < it->n_kids - 1;
		int need = (needs_comma ? L->comma_len : 0) + (use_table ? tmpl->total_len : c->min_total);

		if (remaining < need) {
			if (i > 0) {
				end_line(L);
				start_line(L, depth + 1);
			}
			remaining = avail;
		}
		if (use_table)
			inline_table_row_segment(L, tmpl, c, needs_comma, false);
		else
			inline_element(L, c, needs_comma, NULL);
		remaining -= need;
	}
	L->cur_line_len = L->o.max_total_line_length - remaining;
	write_non_inline_close_bracket(L, it, depth, comma);
	standard_format_end(L, it, comma);
	return true;
}

static bool
can_be_table_row(const Lay *L, const Item *it, int avail)
{
	return it->complexity <= L->o.max_table_row_complexity && it->min_total <= avail;
}

static bool
write_table_section(Lay *L, const Item *it, int depth, int32_t start, int32_t count)
{
	Tmpl *t = tmpl_new(L, L->o.number_alignment);
	int avail;
	int32_t i;

	if (t == NULL)
		return false;
	measure_table_root(L, t, it, true, start, count);
	if (t->type == TC_MIXED)
		return false;
	avail = available_line_space(L, depth + 1) - L->comma_len;
	if (!try_to_fit(L, t, avail))
		return false;
	for (i = start; i < start + count && i < it->n_kids; i++) {
		if (i > 0)
			start_line(L, depth + 1);
		inline_table_row_segment(L, t, &L->items[kid(L, it, i)], i < it->n_kids - 1, true);
		if (i < it->n_kids - 1)
			end_line(L);
		else
			L->cur_line_len = line_prefix_width(L, depth + 1) + t->total_len + L->comma_len;
	}
	return true;
}

static void
write_expanded_section(Lay *L, const Item *it, int depth, Tmpl *ptmpl, int32_t start, int32_t count)
{
	int32_t i;

	for (i = start; i < start + count && i < it->n_kids; i++) {
		if (i > 0)
			start_line(L, depth + 1);
		format_item(L, &L->items[kid(L, it, i)], depth + 1, i < it->n_kids - 1, ptmpl);
		if (i < it->n_kids - 1)
			end_line(L);
	}
}

static void
format_container_expanded(Lay *L, const Item *it, int depth, bool comma, Tmpl *tmpl, const Tmpl *ptmpl)
{
	bool align_props;
	Tmpl *pass;
	int avail;
	int32_t i;

	write_name_part(L, it, ptmpl);
	write_non_inline_opening_bracket(L, it, depth + 1, ptmpl);

	align_props = it->type == IT_OBJECT &&
		      tmpl->name_len - tmpl->name_min <= L->o.max_prop_name_padding &&
		      available_line_space(L, depth + 1) >= atomic_item_size(L, tmpl);
	pass = align_props ? tmpl : NULL;
	if (pass != NULL)
		pass->n_kids = 0;

	/* the runs of children that may be tables */
	avail = available_line_space(L, depth + 1);
	if (depth + 1 < L->o.always_expand_depth) {
		write_expanded_section(L, it, depth, pass, 0, it->n_kids);
	} else if (!(L->o.flags & PROTOBUF_C_JSON_FRACTURED_ALLOW_TABLE_SEGMENTS)) {
		bool all = true;

		for (i = 0; i < it->n_kids && all; i++)
			all = can_be_table_row(L, &L->items[kid(L, it, i)], avail);
		if (!(all && write_table_section(L, it, depth, 0, it->n_kids)))
			write_expanded_section(L, it, depth, pass, 0, it->n_kids);
	} else {
		int32_t run_start = -1;
		bool run_table = false;

		for (i = 0; i <= it->n_kids; i++) {
			bool can = i < it->n_kids && can_be_table_row(L, &L->items[kid(L, it, i)], avail);

			if (run_start >= 0 && (i == it->n_kids || can != run_table)) {
				if (!(run_table && write_table_section(L, it, depth, run_start, i - run_start)))
					write_expanded_section(L, it, depth, pass, run_start, i - run_start);
				run_start = -1;
			}
			if (run_start < 0 && i < it->n_kids) {
				run_start = i;
				run_table = can;
			}
		}
	}
	write_non_inline_close_bracket(L, it, depth, comma);
	standard_format_end(L, it, comma);
}

static void
format_empty_container_expanded(Lay *L, const Item *it, int depth, bool comma, const Tmpl *ptmpl)
{
	write_name_part(L, it, ptmpl);
	emit_open(L, it, PAD_EMPTY);
	end_line(L);
	start_line(L, depth);
	emit_close(L, it, PAD_EMPTY);
	L->cur_line_len = line_prefix_width(L, depth) + 1;
	standard_format_end(L, it, comma);
}

static void
format_container(Lay *L, const Item *it, int depth, bool comma, Tmpl *ptmpl)
{
	bool recursive;
	Tmpl *t;

	if (depth > L->o.always_expand_depth && format_container_inline(L, it, depth, comma, ptmpl))
		return;
	recursive = it->complexity <= L->o.max_compact_array_complexity && it->type == IT_ARRAY;
	t = tmpl_new(L, L->o.number_alignment);
	if (t == NULL)
		return;
	measure_table_root(L, t, it, recursive, 0, it->n_kids);
	if (depth > L->o.always_expand_depth && format_container_compact_multiline(L, it, depth, comma, t, ptmpl))
		return;
	if (it->n_kids == 0)
		format_empty_container_expanded(L, it, depth, comma, ptmpl);
	else
		format_container_expanded(L, it, depth, comma, t, ptmpl);
}

static void
format_item(Lay *L, const Item *it, int depth, bool comma, Tmpl *ptmpl)
{
	if (it->type == IT_ARRAY || it->type == IT_OBJECT) {
		format_container(L, it, depth, comma, ptmpl);
		return;
	}
	inline_element(L, it, comma, ptmpl);
	set_line_length_after_inline(L, it, depth, comma, ptmpl);
}

/* ================================================================== */
/* print */

static void
put_spaces(Out *o, size_t n)
{
	static const char sp[32] = "                                ";

	while (n > 0) {
		size_t k = n < sizeof sp ? n : sizeof sp;

		out_write(o, sp, k);
		n -= k;
	}
}

/* The kind of a name or value event. */
static TokKind
ev_kind(const Ev *e)
{
	switch ((EvType) e->type) {
	case EV_NAME: return TOK_NAME;
	case EV_NUMBER: return TOK_NUMBER;
	case EV_BOOL: return TOK_BOOL;
	case EV_NULL: return TOK_NULL;
	default: return e->is_enum ? TOK_ENUM : TOK_STRING;
	}
}

static void
print_events(Lay *L, Out *o)
{
	const ProtobufCJsonColors *colors = o->w->options.colors;
	size_t i;
	const char *eol = L->o.eol == PROTOBUF_C_JSON_EOL_CRLF ? "\r\n" : "\n";
	size_t eol_len = L->o.eol == PROTOBUF_C_JSON_EOL_CRLF ? 2 : 1;
	size_t prefix_len = L->o.prefix_string != NULL ? strlen(L->o.prefix_string) : 0;

	for (i = 0; i < L->n_ev; i++) {
		const Ev *e = &L->ev[i];
		size_t t;

		if (e->on_new_line) {
			if (i > 0)
				out_write(o, eol, eol_len);
			if (prefix_len > 0)
				out_write(o, L->o.prefix_string, prefix_len);
			for (t = 0; t < e->tabs; t++)
				out_put(o, '\t');
		}
		put_spaces(o, e->indent);
		switch ((EvType) e->type) {
		case EV_OBJ_OPEN: out_punct(o, colors, '{'); break;
		case EV_OBJ_CLOSE: out_punct(o, colors, '}'); break;
		case EV_ARR_OPEN: out_punct(o, colors, '['); break;
		case EV_ARR_CLOSE: out_punct(o, colors, ']'); break;
		case EV_COLON: out_punct(o, colors, ':'); break;
		case EV_COMMA: out_punct(o, colors, ','); break;
		default: {
			const char *color = colors != NULL ? json_color(colors, ev_kind(e)) : NULL;

			if (color != NULL)
				out_str(o, color);
			out_write(o, ev_text(L, e), e->len);
			if (color != NULL)
				out_str(o, colors->reset);
			break;
		}
		}
	}
}

/* ================================================================== */
/* the object */

static int
fractured_print(JsonPrinter *base, const ProtobufCMessage *message, ProtobufCBuffer *buffer)
{
	FracturedPrinter *w = (FracturedPrinter *) base;
	Out walk, out;
	Lay L;
	int ok;

	w->text.base.append = text_append;
	json_out_init(&walk, base, &w->text.base);
	ok = json_print_walk(&walk, message);
	json_out_flush(&walk);
	if (ok && (w->failed || w->text.failed))
		ok = 0;
	if (ok && w->n_ev > 0xfffffff0u)
		ok = 0;
	if (ok) {
		memset(&L, 0, sizeof L);
		L.ev = w->ev;
		L.n_ev = w->n_ev;
		L.text = w->text.data != NULL ? w->text.data : "";
		L.o = w->fo;
		L.comma_pad = (L.o.flags & PROTOBUF_C_JSON_FRACTURED_COMMA_PADDING) != 0;
		L.colon_pad = (L.o.flags & PROTOBUF_C_JSON_FRACTURED_COLON_PADDING) != 0;
		L.simple_pad = (L.o.flags & PROTOBUF_C_JSON_FRACTURED_SIMPLE_BRACKET_PADDING) != 0;
		L.nested_pad = (L.o.flags & PROTOBUF_C_JSON_FRACTURED_NESTED_BRACKET_PADDING) != 0;
		L.comma_len = 1 + L.comma_pad;
		L.colon_len = 1 + L.colon_pad;
		L.prefix_len = L.o.prefix_string != NULL ? utf8_width(L.o.prefix_string, strlen(L.o.prefix_string)) : 0;
		if (build_items(&L) && L.n_items > 0) {
			compute_lengths(&L);
			L.on_new_line = 1;		/* (the first line has no line break before it) */
			start_line(&L, 0);
			format_item(&L, &L.items[0], 0, false, NULL);
			if (!L.oom) {
				json_out_init(&out, base, buffer);
				print_events(&L, &out);
				if (w->base.options.flags & PROTOBUF_C_JSON_PRINT_NEWLINE)
					out_write(&out, L.o.eol == PROTOBUF_C_JSON_EOL_CRLF ? "\r\n" : "\n",
						  L.o.eol == PROTOBUF_C_JSON_EOL_CRLF ? 2 : 1);
				json_out_flush(&out);
				if (w->base.options.flags & PROTOBUF_C_JSON_PRINT_SECURE)
					json_print_wipe(out.buf, sizeof out.buf);
			} else {
				ok = 0;
			}
		} else {
			ok = 0;
		}
		if (w->base.options.flags & PROTOBUF_C_JSON_PRINT_SECURE) {
			if (L.norm != NULL)
				json_print_wipe(L.norm, L.norm_cap);
		}
		free(L.norm);
		arena_free(&L);
	}
	if (w->base.options.flags & PROTOBUF_C_JSON_PRINT_SECURE)
		json_print_wipe(walk.buf, sizeof walk.buf);
	return ok;
}

static void
fractured_destroy(JsonPrinter *base)
{
	FracturedPrinter *w = (FracturedPrinter *) base;

	if (w->base.options.flags & PROTOBUF_C_JSON_PRINT_SECURE) {
		if (w->text.data != NULL)
			json_print_wipe(w->text.data, w->text.cap);
		if (w->ev != NULL)
			json_print_wipe(w->ev, w->cap_ev * sizeof *w->ev);
	}
	free(w->text.data);
	free(w->ev);
	free(w->prefix_copy);
	free(w);
}

JsonPrinter *
json_fractured_printer_new(const ProtobufCJsonPrintOptions *options)
{
	FracturedPrinter *w = calloc(1, sizeof *w);
	ProtobufCJsonFracturedOptions def = PROTOBUF_C_JSON_FRACTURED_OPTIONS_INIT;

	if (w == NULL)
		return NULL;
	w->base.options = *options;
	w->base.print = fractured_print;
	w->base.destroy = fractured_destroy;
	w->base.open = frac_open;
	w->base.item = frac_item;
	w->base.close = frac_close;
	w->base.name_end = frac_name_end;
	w->base.tok_begin = frac_tok_begin;
	w->base.tok_end = frac_tok_end;
	w->fo = def;
	if (options->fractured != NULL) {
		size_t n = options->fractured->struct_size;

		/* a struct from before a field was added keeps the default of the fields it lacks */
		memcpy(&w->fo, options->fractured, n < sizeof w->fo ? n : sizeof w->fo);
		w->fo.struct_size = sizeof w->fo;
	}
	if (w->fo.prefix_string != NULL) {		/* the caller's string must not be needed after this */
		size_t n = strlen(w->fo.prefix_string) + 1;

		w->prefix_copy = malloc(n);
		if (w->prefix_copy == NULL) {
			free(w);
			return NULL;
		}
		memcpy(w->prefix_copy, w->fo.prefix_string, n);
		w->fo.prefix_string = w->prefix_copy;
	}
	return &w->base;
}
