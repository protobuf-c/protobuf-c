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
 * A streaming JSON parser for protobuf messages, in two parts:
 *
 *   1. THE BUILDER makes messages from the pieces of a JSON value. It knows the
 *      descriptors and does all the converting: names, numbers, escapes,
 *      base64, everything that depends on the type of a field. Its interface is
 *      protobuf-c-json-builder.h (not installed).
 *
 *   2. THE LEXER, which is the public parser (protobuf-c-json.h), looks at each
 *      byte once, checks that the input is JSON, and gives the pieces to the
 *      builder. It holds no text itself: a string or a number that is split
 *      between calls to feed() goes to the builder in the pieces it came in, so
 *      there is no limit to how the input may be cut up, and no buffer to grow.
 *
 * The two meet only through protobuf-c-json-builder.h.
 */

#include <float.h>
#include <locale.h>
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "protobuf-c-json.h"
#include "protobuf-c-json-builder.h"
#include "protobuf-c-json-internal.h"
#include "protobuf-c-text-parse-helpers.h"

/* The code is written with the usual case in line, and what is rare (growing a
 * pad, an error, the odd types) apart, so that the usual case stays small. */
#define COLD __attribute__((noinline, cold))
#define SLOW __attribute__((noinline))

#define DEFAULT_MAX_DEPTH	100

/* ---- used by both parts ---- */

static void *
sys_alloc(void *data, size_t size)
{
	(void) data;
	return malloc(size);
}

static void
sys_free(void *data, void *ptr)
{
	(void) data;
	free(ptr);
}

static ProtobufCAllocator sys_allocator = { sys_alloc, sys_free, NULL };

static void
wipe(void *p, size_t n)
{
	volatile uint8_t *v = p;

	while (n-- > 0)
		*v++ = 0;
}

/* ========================================================================
 * ========================================================================
 *
 *   PART 1: THE BUILDER
 *
 *   From the pieces of a JSON value to a ProtobufCMessage.
 *   Interface: protobuf-c-json-builder.h.
 *
 * ========================================================================
 * ======================================================================== */

#define DEFAULT_MIN_PAD		256
#define PAD_ROUND		8
#define PAD_ROUND_UP(v)		(((v) + PAD_ROUND - 1) / PAD_ROUND * PAD_ROUND)

/* ------------------------------------------------------------------ */
/* pads */


/* What a pad that moved was: the pointers into [old_base, old_base+old_size)
 * are to be changed to point into the same offsets from new_base. */
typedef struct {
	const uint8_t *old_base;
	size_t old_size;
	uint8_t *new_base;
} Move;


static void
b_free(Builder *b, void *p, size_t used)
{
	if (p == NULL)
		return;
	if (b->secure)
		wipe(p, used);
	b->alloc.free(b->alloc.allocator_data, p);
}

/* Room for n more bytes at the end of the pad; returns where they are, or NULL
 * if out of memory. If the data had to move, `mv` says from where to where
 * (old_size 0 if it did not). The efficiency of this is that it rarely moves:
 * the pads quickly get big enough, and are reused. */
static uint8_t *
pad_alloc(Builder *b, Pad *pad, size_t n, Move *mv)
{
	size_t need = pad->cur_size + n;
	uint8_t *p;

	mv->old_size = 0;
	if (need > pad->allocated) {
		size_t cap = need + need / 2;
		uint8_t *nd;

		if (cap < b->min_pad)
			cap = b->min_pad;
		cap = PAD_ROUND_UP(cap);
		nd = b->alloc.alloc(b->alloc.allocator_data, cap);
		if (nd == NULL)
			return NULL;
		if (pad->cur_size > 0)
			memcpy(nd, pad->data, pad->cur_size);
		mv->old_base = pad->data;
		mv->old_size = pad->cur_size;
		mv->new_base = nd;
		b_free(b, pad->data, pad->allocated);
		pad->data = nd;
		pad->allocated = cap;
		b->n_moves++;
	}
	p = pad->data + pad->cur_size;
	pad->cur_size = need;
	return p;
}

/* ------------------------------------------------------------------ */
/* errors */

COLD static BuilderResult
fail(Builder *b, ProtobufCJsonErrorCode code, const char *fmt, ...)
{
	va_list ap;

	b->error.code = code;
	va_start(ap, fmt);
	vsnprintf(b->error.message, sizeof b->error.message, fmt, ap);
	va_end(ap);
	return BUILDER_ERROR;
}

COLD static BuilderResult
nomem(Builder *b)
{
	return fail(b, PROTOBUF_C_JSON_ERROR_NOMEM, "out of memory");
}

const ProtobufCJsonError *
builder_error(const Builder *b)
{
	return &b->error;
}

/* ------------------------------------------------------------------ */
/* field layout */

static bool
is_bd(const ProtobufCFieldDescriptor *f)
{
	return (f->flags & PROTOBUF_C_FIELD_FLAG_REPRESENTED_AS_BINARY_DATA) != 0 &&
	       (f->type == PROTOBUF_C_TYPE_STRING || f->type == PROTOBUF_C_TYPE_MESSAGE);
}

static bool
is_repeated(const ProtobufCFieldDescriptor *f)
{
	return f->label == PROTOBUF_C_LABEL_REPEATED;
}

/* A string or bytes field whose value is a ProtobufCBinaryData. */
static bool
is_bd_value(const ProtobufCFieldDescriptor *f)
{
	return f->type == PROTOBUF_C_TYPE_BYTES || is_bd(f);
}

static size_t
elt_size(const ProtobufCFieldDescriptor *f)
{
	switch (f->type) {
	case PROTOBUF_C_TYPE_INT32:
	case PROTOBUF_C_TYPE_SINT32:
	case PROTOBUF_C_TYPE_SFIXED32:
	case PROTOBUF_C_TYPE_UINT32:
	case PROTOBUF_C_TYPE_FIXED32:
	case PROTOBUF_C_TYPE_FLOAT:
	case PROTOBUF_C_TYPE_ENUM:
		return 4;
	case PROTOBUF_C_TYPE_INT64:
	case PROTOBUF_C_TYPE_SINT64:
	case PROTOBUF_C_TYPE_SFIXED64:
	case PROTOBUF_C_TYPE_UINT64:
	case PROTOBUF_C_TYPE_FIXED64:
	case PROTOBUF_C_TYPE_DOUBLE:
		return 8;
	case PROTOBUF_C_TYPE_BOOL:
		return sizeof(protobuf_c_boolean);
	case PROTOBUF_C_TYPE_STRING:
	case PROTOBUF_C_TYPE_MESSAGE:
		return is_bd(f) ? sizeof(ProtobufCBinaryData) : sizeof(void *);
	case PROTOBUF_C_TYPE_BYTES:
		return sizeof(ProtobufCBinaryData);
	}
	return 8;
}

/* Copy a value of a field: the sizes are few, and a constant size is copied
 * with a load and a store, where a size that is known only at run time is a call. */
static inline void
copy_elt(void *to, const void *from, size_t n)
{
	switch (n) {
	case 4: memcpy(to, from, 4); break;
	case 8: memcpy(to, from, 8); break;
	case 16: memcpy(to, from, 16); break;
	default: memcpy(to, from, n); break;
	}
}

static void *
member(ProtobufCMessage *m, const ProtobufCFieldDescriptor *f)
{
	return (char *) m + f->offset;
}

static size_t *
count_of(ProtobufCMessage *m, const ProtobufCFieldDescriptor *f)
{
	return (size_t *) ((char *) m + f->quantifier_offset);
}

static uint32_t *
case_of(ProtobufCMessage *m, const ProtobufCFieldDescriptor *f)
{
	return (uint32_t *) ((char *) m + f->quantifier_offset);
}

/* A member of a oneof is there only if it is the one that is set. */
static bool
is_active(ProtobufCMessage *m, const ProtobufCFieldDescriptor *f)
{
	return !(f->flags & PROTOBUF_C_FIELD_FLAG_ONEOF) || *case_of(m, f) == f->id;
}

/* ------------------------------------------------------------------ */
/* moving pads: correct the pointers into a pad that has moved */

static inline void
fix(void *slot, const Move *mv)
{
	void **s = slot;
	uintptr_t d = (uintptr_t) *s - (uintptr_t) mv->old_base;

	if (d < mv->old_size)		/* (unsigned: also false below the block) */
		*s = mv->new_base + d;
}

typedef enum { FIX_MESSAGES, FIX_REPEATED, FIX_STR } FixKind;

/* Visit the messages of `pad`, which holds whole messages (only the first
 * `size` bytes: a message just made room for is not there yet), and correct
 * in each the pointers of the given kind. */
static void
fix_in_messages(Pad *pad, FixKind kind, const Move *mv)
{
	size_t off = 0;

	while (off < pad->cur_size) {
		ProtobufCMessage *m = (ProtobufCMessage *) (pad->data + off);
		const ProtobufCMessageDescriptor *d = m->descriptor;
		unsigned i;

		off += PAD_ROUND_UP(d->sizeof_message);
		for (i = 0; i < d->n_fields; i++) {
			const ProtobufCFieldDescriptor *f = d->fields + i;

			if (is_repeated(f)) {
				void **arr = member(m, f);
				size_t n = *count_of(m, f), j;

				if (*arr == NULL)
					continue;
				if (kind == FIX_REPEATED) {
					fix(arr, mv);
					continue;
				}
				if (kind == FIX_MESSAGES) {
					/* an array of pointers to messages */
					if (f->type == PROTOBUF_C_TYPE_MESSAGE && !is_bd(f))
						for (j = 0; j < n; j++)
							fix((void **) *arr + j, mv);
				} else if (f->type == PROTOBUF_C_TYPE_STRING && !is_bd(f)) {
					for (j = 0; j < n; j++)
						fix((void **) *arr + j, mv);
				} else if (is_bd_value(f)) {
					ProtobufCBinaryData *bd = *arr;

					for (j = 0; j < n; j++)
						fix(&bd[j].data, mv);
				}
				continue;
			}
			if (!is_active(m, f))
				continue;
			if (kind == FIX_MESSAGES) {
				if (f->type == PROTOBUF_C_TYPE_MESSAGE && !is_bd(f))
					fix(member(m, f), mv);
			} else if (kind == FIX_STR) {
				if (f->type == PROTOBUF_C_TYPE_STRING && !is_bd(f))
					fix(member(m, f), mv);
				else if (is_bd_value(f))
					fix(&((ProtobufCBinaryData *) member(m, f))->data, mv);
			}
		}
	}
}

/* The messages of level k have moved: the pointers to them are in the
 * singular message fields and the message arrays of level k-1, and in the
 * level's own cur_message. */
static void
move_message_pointers(Builder *b, unsigned k, const Move *mv)
{
	if (k > 0)
		fix_in_messages(&b->levels[k - 1].messages, FIX_MESSAGES, mv);
	fix(&b->levels[k].cur_message, mv);
}

/* The arrays of level k have moved: the pointers to them are in the repeated
 * fields of the messages of the level. */
static void
move_repeated_pointers(Builder *b, unsigned k, const Move *mv)
{
	fix_in_messages(&b->levels[k].messages, FIX_REPEATED, mv);
}

/* The strings of level k have moved: the pointers are in the string and bytes
 * fields of its messages, and in the elements of their arrays. */
static void
move_string_pointers(Builder *b, unsigned k, const Move *mv)
{
	fix_in_messages(&b->levels[k].messages, FIX_STR, mv);
}

typedef enum { POOL_MESSAGES, POOL_REPEATED, POOL_STR } Pool;

/* Room for n bytes in a pad of level k, with the pointers into the pad
 * corrected if it moved. The new bytes are not yet part of anything. */
SLOW static uint8_t *
level_alloc_slow(Builder *b, unsigned k, Pool pool, size_t n)
{
	Level *L = &b->levels[k];
	Pad *pad = pool == POOL_MESSAGES ? &L->messages :
		   pool == POOL_REPEATED ? &L->repeated : &L->str;
	Move mv;
	uint8_t *p = pad_alloc(b, pad, n, &mv);

	if (p != NULL && mv.old_size > 0) {
		switch (pool) {
		case POOL_MESSAGES:
			move_message_pointers(b, k, &mv);
			break;
		case POOL_REPEATED:
			move_repeated_pointers(b, k, &mv);
			break;
		case POOL_STR:
			move_string_pointers(b, k, &mv);
			break;
		}
	}
	return p;
}

/* The usual case: room in the pad. (A pad that has to grow, and move, is the
 * rare one, and is apart.) */
static inline uint8_t *
level_alloc(Builder *b, unsigned k, Pool pool, size_t n)
{
	Level *L = &b->levels[k];
	Pad *pad = pool == POOL_MESSAGES ? &L->messages :
		   pool == POOL_REPEATED ? &L->repeated : &L->str;

	if (pad->cur_size + n <= pad->allocated) {
		uint8_t *p = pad->data + pad->cur_size;

		pad->cur_size += n;
		return p;
	}
	return level_alloc_slow(b, k, pool, n);
}

/* ------------------------------------------------------------------ */
/* the builder */

/* Look through the messages that those of `d` hold, for Any. There may be
 * only one descriptor of it. */
typedef struct {
	const void **v;
	size_t n, cap;
} Visited;

static int
scan_walk(Builder *b, Visited *vs, const ProtobufCMessageDescriptor *d)
{
	unsigned i;
	size_t j;

	for (j = 0; j < vs->n; j++)
		if (vs->v[j] == d)
			return 0;
	if (vs->n == vs->cap) {
		size_t cap = vs->cap ? vs->cap * 2 : 32;
		const void **nv = b->alloc.alloc(b->alloc.allocator_data, cap * sizeof *nv);

		if (nv == NULL)
			return -1;
		if (vs->n > 0)
			memcpy(nv, vs->v, vs->n * sizeof *nv);
		b_free(b, vs->v, vs->cap * sizeof *vs->v);
		vs->v = nv;
		vs->cap = cap;
	}
	vs->v[vs->n++] = d;
	if (json_wkt_kind(d) == WKT_ANY) {
		if (b->any_desc != NULL && b->any_desc != d)
			return -2;
		b->any_desc = d;
	}
	for (i = 0; i < d->n_fields; i++) {
		const ProtobufCFieldDescriptor *f = d->fields + i;
		int rc;

		if (f->type == PROTOBUF_C_TYPE_MESSAGE && f->descriptor != NULL) {
			rc = scan_walk(b, vs, f->descriptor);
			if (rc != 0)
				return rc;
		}
	}
	return 0;
}

/* 0, -1 out of memory, -2 a second descriptor for Any. */
static int
scan_any(Builder *b, const ProtobufCMessageDescriptor *root)
{
	Visited vs = { NULL, 0, 0 };
	int rc = scan_walk(b, &vs, root);

	b_free(b, vs.v, vs.cap * sizeof *vs.v);
	return rc;
}

static bool
builder_init_internal(Builder *b, const ProtobufCMessageDescriptor *root, const BuilderOptions *o,
		      bool scan)
{
	BuilderOptions def = { 0 };
	ProtobufCAllocator *a;

	if (o == NULL)
		o = &def;
	a = o->allocator;
	memset(b, 0, sizeof *b);
	if (a != NULL) {
		b->alloc = *a;
	} else {
		b->alloc.alloc = sys_alloc;
		b->alloc.free = sys_free;
	}
	b->root_desc = root;
	b->flags = o->flags;
	b->secure = (o->flags & PROTOBUF_C_JSON_PARSER_SECURE) != 0;
	b->max_depth = o->max_depth ? o->max_depth : DEFAULT_MAX_DEPTH;
	b->min_pad = o->min_pad_size ? o->min_pad_size : DEFAULT_MIN_PAD;
	b->resolve = o->resolve;
	b->resolve_data = o->resolve_data;
	if (scan && root != NULL) {
		int rc = scan_any(b, root);

		if (rc != 0) {
			if (o->error != NULL) {
				memset(o->error, 0, sizeof *o->error);
				o->error->code = rc == -1 ? PROTOBUF_C_JSON_ERROR_NOMEM :
						 PROTOBUF_C_JSON_ERROR_UNSUPPORTED;
				snprintf(o->error->message, sizeof o->error->message, "%s",
					 rc == -1 ? "out of memory" :
					 "the messages have more than one descriptor for google.protobuf.Any");
			}
			builder_clear(b);
			return false;
		}
	}
	return true;
}

bool
builder_init(Builder *b, const ProtobufCMessageDescriptor *root, const BuilderOptions *o)
{
	return builder_init_internal(b, root, o, true);
}

static Builder *
builder_new_internal(const ProtobufCMessageDescriptor *root, const BuilderOptions *o, bool scan)
{
	ProtobufCAllocator *a = o != NULL ? o->allocator : NULL;
	Builder *b = a != NULL ? a->alloc(a->allocator_data, sizeof *b) : malloc(sizeof *b);

	if (b == NULL)
		return NULL;
	if (!builder_init_internal(b, root, o, scan)) {
		if (a != NULL)
			a->free(a->allocator_data, b);
		else
			free(b);
		return NULL;
	}
	return b;
}

Builder *
builder_new(const ProtobufCMessageDescriptor *root, const BuilderOptions *o)
{
	return builder_new_internal(root, o, true);
}

void
builder_clear(Builder *b)
{
	unsigned i;

	for (i = 0; i < b->n_levels; i++) {
		Level *L = &b->levels[i];

		b_free(b, L->messages.data, L->messages.allocated);
		b_free(b, L->repeated.data, L->repeated.allocated);
		b_free(b, L->str.data, L->str.allocated);
		b_free(b, L->seen, L->seen_cap);
	}
	b_free(b, b->levels, b->n_levels * sizeof *b->levels);
	b_free(b, b->tmp.data, b->tmp.allocated);
	builder_free(b->child);
	while (b->any_types != NULL) {
		AnyType *t = b->any_types;

		b->any_types = t->next;
		b_free(b, t, sizeof *t);
	}
	if (b->secure)
		wipe(b, sizeof *b);
}

void
builder_free(Builder *b)
{
	ProtobufCAllocator a;

	if (b == NULL)
		return;
	a = b->alloc;
	builder_clear(b);
	a.free(a.allocator_data, b);
}

void
builder_reset(Builder *b)
{
	unsigned i;

	for (i = 0; i < b->n_levels; i++) {
		Level *L = &b->levels[i];

		if (b->secure) {
			wipe(L->messages.data, L->messages.cur_size);
			wipe(L->repeated.data, L->repeated.cur_size);
			wipe(L->str.data, L->str.cur_size);
			wipe(L->seen, L->seen_cap);
		}
		L->messages.cur_size = 0;
		L->repeated.cur_size = 0;
		L->str.cur_size = 0;
		L->cur_message = NULL;
		L->cur_field = NULL;
		L->in_array = false;
		L->in_map = false;
		L->implicit = IMPL_NONE;
	}
	b->skip_on = false;
	b->redir = false;
	b->special = false;
	if (b->child != NULL)
		builder_reset(b->child);
	if (b->secure)
		wipe(b->tmp.data, b->tmp.cur_size);
	b->tmp.cur_size = 0;
	b->depth = 0;
	b->done = false;
}

bool
builder_done(const Builder *b)
{
	return b->done;
}

const ProtobufCMessage *
builder_root(const Builder *b)
{
	return b->done ? (const ProtobufCMessage *) b->levels[0].messages.data : NULL;
}

unsigned
builder_depth(const Builder *b)
{
	return b->depth;
}

size_t
builder_n_moves(const Builder *b)
{
	return b->n_moves + (b->child != NULL ? builder_n_moves(b->child) : 0);
}

const ProtobufCFieldDescriptor *
builder_cur_field(const Builder *b)
{
	return b->depth > 0 ? b->levels[b->depth - 1].cur_field : NULL;
}

bool
builder_in_array(const Builder *b)
{
	return b->depth > 0 && b->levels[b->depth - 1].in_array;
}

/* ------------------------------------------------------------------ */
/* skipping the value of a field that is ignored */

typedef enum { EV_NAME, EV_SCALAR, EV_PIECE, EV_OPEN, EV_CLOSE } SkipEvent;

/* While skipping, every event only keeps track of the nesting. `done` is for
 * EV_PIECE, the pieces of a string or number: only the last ends a value. */
static BuilderResult
skip_event(Builder *b, SkipEvent ev, bool done)
{
	switch (ev) {
	case EV_NAME:
		break;
	case EV_PIECE:
		if (!done)
			break;
		/* fall through */
	case EV_SCALAR:
		if (b->skip_depth == 0)
			b->skip_on = b->special = false;
		break;
	case EV_OPEN:
		b->skip_depth++;
		break;
	case EV_CLOSE:
		if (b->skip_depth > 0 && --b->skip_depth == 0)
			b->skip_on = b->special = false;
		break;
	}
	return BUILDER_OK;
}

static BuilderResult redirect_done(Builder *b, SkipEvent ev, BuilderResult r);
static const char *printable(const char *s, size_t n, char *out, size_t cap);

/* The first thing that every call does: while the value of an unknown field
 * is skipped, or the content of an Any goes to the child builder (`fwd`, the
 * same call on the child), there is nothing else to do. One flag to test. */
#define SKIPPING(b, ev, done, fwd) \
	do { if ((b)->special) { \
		if (!(b)->redir) \
			return skip_event((b), (ev), (done)); \
		return redirect_done((b), (ev), (fwd)); \
	} } while (0)

typedef enum { EVT_OBJECT, EVT_ARRAY, EVT_STRING, EVT_NUMBER, EVT_BOOL, EVT_NULL } Evt;
typedef enum { PRE_CONTINUE, PRE_CONSUMED, PRE_ERROR } Pre;
static Pre wkt_prelude_slow(Builder *b, Evt ev);

/* Only a field that is a message can have a value that needs a message opened. */
static inline Pre
wkt_prelude(Builder *b, Evt ev)
{
	const Level *L;

	if (b->depth == 0)
		return PRE_CONTINUE;
	L = &b->levels[b->depth - 1];
	if (L->cur_field == NULL || L->cur_field->type != PROTOBUF_C_TYPE_MESSAGE)
		return PRE_CONTINUE;
	return wkt_prelude_slow(b, ev);
}

/* ------------------------------------------------------------------ */
/* storing values */

/* Mark the singular field `f` of m as set (the has_ flag, or the case of its
 * oneof). Fails if another member of the oneof is set already. */
static BuilderResult
claim_oneof(Builder *b, ProtobufCMessage *m, const ProtobufCFieldDescriptor *f)
{
	if ((f->flags & PROTOBUF_C_FIELD_FLAG_ONEOF) && *case_of(m, f) != 0)
		return fail(b, PROTOBUF_C_JSON_ERROR_ONEOF,
			    "field %s: another member of its oneof is set", f->name);
	return BUILDER_OK;
}

static void
mark_present(ProtobufCMessage *m, const ProtobufCFieldDescriptor *f)
{
	if (f->flags & PROTOBUF_C_FIELD_FLAG_ONEOF)
		*case_of(m, f) = f->id;
	else if (f->label == PROTOBUF_C_LABEL_OPTIONAL && f->quantifier_offset != 0)
		*(protobuf_c_boolean *) ((char *) m + f->quantifier_offset) = 1;
}

/* Append an element to the array of field f of the message of level k. The
 * count and pointer of the field are kept right at every step: the array
 * grows at the end of the repeated pad, and nothing else goes there until
 * the array is finished (only one message of a level is open at a time, and
 * only one of its fields). */
static BuilderResult
push_element(Builder *b, unsigned k, const ProtobufCFieldDescriptor *f,
	     const void *elt)
{
	Level *L = &b->levels[k];
	size_t es = elt_size(f);
	size_t *n;
	void **arr;
	uint8_t *p;

	if (*count_of(L->cur_message, f) != 0 && L->repeated.cur_size + es <= L->repeated.allocated) {
		/* the usual case: room for one more */
		p = L->repeated.data + L->repeated.cur_size;
		L->repeated.cur_size += es;
		copy_elt(p, elt, es);
		(*count_of(L->cur_message, f))++;
		return BUILDER_OK;
	}
	if (*count_of(L->cur_message, f) == 0) {
		/* the start of the array: aligned */
		size_t pad = PAD_ROUND_UP(L->repeated.cur_size) - L->repeated.cur_size;

		if (pad > 0 && level_alloc(b, k, POOL_REPEATED, pad) == NULL)
			return nomem(b);
	}
	p = level_alloc(b, k, POOL_REPEATED, es);
	if (p == NULL)
		return nomem(b);
	L = &b->levels[k];
	n = count_of(L->cur_message, f);
	arr = member(L->cur_message, f);
	if (*n == 0)
		*arr = p;
	copy_elt(p, elt, es);
	(*n)++;
	return BUILDER_OK;
}

static void value_done(Builder *b);

/* The open message is complete: leave it. */
static void
finish_level(Builder *b)
{
	if (--b->depth == 0)
		b->done = true;
	else
		value_done(b);
}

/* The value of the field being read is complete. If that field was the value
 * of a map entry, or the only one of a wrapper or a Value, the message that
 * has it is complete too: leave it (which may complete another). */
static void
value_done(Builder *b)
{
	Level *L;

	if (b->depth == 0)
		return;
	L = &b->levels[b->depth - 1];
	if ((L->implicit == IMPL_AUTO || (L->implicit == IMPL_ENTRY && L->entry_stage == 1)) &&
	    L->cur_field == NULL && !L->in_array) {
		L->implicit = IMPL_NONE;
		finish_level(b);
	}
}

/* Store a value of the current field: as the field, or as the next element.
 * `elt` is in the field's representation (elt_size bytes). */
static BuilderResult
store(Builder *b, const void *elt)
{
	unsigned k = b->depth - 1;
	Level *L = &b->levels[k];
	const ProtobufCFieldDescriptor *f = L->cur_field;
	BuilderResult r;

	if (is_repeated(f))
		return push_element(b, k, f, elt);
	r = claim_oneof(b, L->cur_message, f);
	if (r != BUILDER_OK)
		return r;
	copy_elt(member(L->cur_message, f), elt, elt_size(f));
	mark_present(L->cur_message, f);
	L->cur_field = NULL;
	value_done(b);
	return BUILDER_OK;
}

/* The current field, if there is a value to be stored for it. */
COLD static const ProtobufCFieldDescriptor *
value_field_slow(Builder *b)
{
	Level *L;

	if (b->depth == 0 || b->done) {
		fail(b, PROTOBUF_C_JSON_ERROR_SYNTAX, "a value outside of an object");
		return NULL;
	}
	L = &b->levels[b->depth - 1];
	if (L->cur_field == NULL) {
		fail(b, PROTOBUF_C_JSON_ERROR_SYNTAX, "a value where a field name is expected");
		return NULL;
	}
	if (is_repeated(L->cur_field) && !L->in_array) {
		fail(b, PROTOBUF_C_JSON_ERROR_TYPE, "field %s: an array is expected",
		     L->cur_field->name);
		return NULL;
	}
	if (!is_repeated(L->cur_field) && L->in_array) {
		fail(b, PROTOBUF_C_JSON_ERROR_SYNTAX, "an array in an array");
		return NULL;
	}
	return L->cur_field;
}

/* The current field, if there is a value to be stored for it: the field is
 * known, and it is repeated if and only if we are in its array. */
static inline const ProtobufCFieldDescriptor *
value_field(Builder *b)
{
	if (b->depth > 0 && !b->done) {
		const Level *L = &b->levels[b->depth - 1];
		const ProtobufCFieldDescriptor *f = L->cur_field;

		if (f != NULL && is_repeated(f) == L->in_array)
			return f;
	}
	return value_field_slow(b);
}

COLD static BuilderResult
wrong_type(Builder *b, const ProtobufCFieldDescriptor *f)
{
	return fail(b, PROTOBUF_C_JSON_ERROR_TYPE, "field %s: a value of the wrong type", f->name);
}

BuilderResult
builder_set_bool(Builder *b, bool v)
{
	const ProtobufCFieldDescriptor *f;
	protobuf_c_boolean x = v;

	SKIPPING(b, EV_SCALAR, true, builder_set_bool(b->child, v));
	switch (wkt_prelude(b, EVT_BOOL)) {
	case PRE_ERROR: return BUILDER_ERROR;
	case PRE_CONSUMED: return BUILDER_OK;
	case PRE_CONTINUE: break;
	}
	f = value_field(b);
	if (f == NULL)
		return BUILDER_ERROR;
	if (f->type != PROTOBUF_C_TYPE_BOOL)
		return wrong_type(b, f);
	return store(b, &x);
}

/* A value that is "ignored" (an enum that is not known, with the flag) is
 * treated as null: the field stays unset, the element is left out. */
static BuilderResult
ignore_value(Builder *b)
{
	Level *L = &b->levels[b->depth - 1];

	if (!L->in_array) {
		L->seen[L->cur_field - L->cur_message->descriptor->fields] = 1;
		L->cur_field = NULL;
		value_done(b);
	}
	return BUILDER_OK;
}

BuilderResult
builder_set_null(Builder *b)
{
	Level *L;

	SKIPPING(b, EV_SCALAR, true, builder_set_null(b->child));
	switch (wkt_prelude(b, EVT_NULL)) {
	case PRE_ERROR: return BUILDER_ERROR;
	case PRE_CONSUMED: return BUILDER_OK;
	case PRE_CONTINUE: break;
	}
	if (b->depth == 0 || b->levels[b->depth - 1].cur_field == NULL)
		return fail(b, PROTOBUF_C_JSON_ERROR_SYNTAX, "null where a field name is expected");
	L = &b->levels[b->depth - 1];
	if (L->in_array)
		return fail(b, PROTOBUF_C_JSON_ERROR_TYPE, "field %s: null in an array",
			    L->cur_field->name);
	{
		const ProtobufCFieldDescriptor *f = L->cur_field;
		const ProtobufCEnumDescriptor *e = f->type == PROTOBUF_C_TYPE_ENUM ? f->descriptor : NULL;

		/* null is the value of a NullValue, the only one it has */
		if (e != NULL && !is_repeated(f) && e->name != NULL &&
		    strcmp(e->name, "google.protobuf.NullValue") == 0) {
			int32_t zero = 0;

			return store(b, &zero);
		}
	}
	return ignore_value(b);
}

/* ------------------------------------------------------------------ */
/* well-known types: the ones that have a JSON form of their own */

static BuilderResult push_message(Builder *b, const ProtobufCMessageDescriptor *d,
				  const ProtobufCFieldDescriptor *f);

/* The kind of well-known type of the message field that is being given a
 * value (in an array, one of the elements), WKT_NONE if it is none. */
static JsonWkt
cur_wkt(const Level *L)
{
	const ProtobufCFieldDescriptor *f = L->cur_field;

	if (f == NULL || f->type != PROTOBUF_C_TYPE_MESSAGE || is_bd(f) || L->in_map ||
	    (is_repeated(f) && !L->in_array))
		return WKT_NONE;
	return json_wkt_kind(f->descriptor);
}

/* Open the message that is the value of the current field f, of level k-1. */
static BuilderResult
begin_message_value(Builder *b, const ProtobufCFieldDescriptor *f)
{
	if (!is_repeated(f)) {
		BuilderResult r = claim_oneof(b, b->levels[b->depth - 1].cur_message, f);

		if (r != BUILDER_OK)
			return r;
	}
	return push_message(b, f->descriptor, f);
}

/* The Struct just opened is a JSON object: its `fields` is a map. */
static BuilderResult
open_struct(Builder *b)
{
	Level *L = &b->levels[b->depth - 1];
	const ProtobufCMessageDescriptor *d = L->cur_message->descriptor;
	const ProtobufCFieldDescriptor *mf = json_wkt_field(d, 1, PROTOBUF_C_TYPE_MESSAGE);

	if (mf == NULL || !is_repeated(mf))
		return fail(b, PROTOBUF_C_JSON_ERROR_UNSUPPORTED,
			    "the descriptor of %s lacks the fields of the well-known type", d->name);
	L->seen[mf - d->fields] = 2;
	L->cur_field = mf;
	L->in_map = true;
	L->implicit = IMPL_STRUCT;
	return BUILDER_OK;
}

/* A value is coming for a field of a type that the JSON writes as a bare
 * value: Value takes any, a wrapper (Int32Value...) the value of its field.
 * They have no braces, so open the message here, to have the value stored
 * in it by the usual code, and to be left when it is. */
static Pre
wkt_prelude_slow(Builder *b, Evt ev)
{
	Level *L;
	const ProtobufCFieldDescriptor *f, *chosen = NULL;
	const ProtobufCMessageDescriptor *d;
	JsonWkt kind;
	BuilderResult r;

	if (b->depth == 0)
		return PRE_CONTINUE;
	L = &b->levels[b->depth - 1];
	kind = cur_wkt(L);
	if (kind != WKT_VALUE && kind != WKT_WRAPPER)
		return PRE_CONTINUE;
	f = L->cur_field;
	d = f->descriptor;
	if (kind == WKT_WRAPPER) {
		unsigned i;

		if (ev == EVT_NULL)
			return PRE_CONTINUE;		/* the field is unset, as for any */
		if (ev == EVT_OBJECT || ev == EVT_ARRAY) {
			fail(b, PROTOBUF_C_JSON_ERROR_TYPE, "field %s: a bare value is expected",
			     f->name);
			return PRE_ERROR;
		}
		for (i = 0; i < d->n_fields; i++)
			if (d->fields[i].id == 1)
				chosen = d->fields + i;
		if (chosen == NULL || is_repeated(chosen) || chosen->type == PROTOBUF_C_TYPE_MESSAGE) {
			fail(b, PROTOBUF_C_JSON_ERROR_UNSUPPORTED,
			     "the descriptor of %s lacks the fields of the well-known type", d->name);
			return PRE_ERROR;
		}
	} else {
		static const struct { uint32_t id; ProtobufCType type; } want[6] = {
			{ 1, PROTOBUF_C_TYPE_ENUM }, { 2, PROTOBUF_C_TYPE_DOUBLE },
			{ 3, PROTOBUF_C_TYPE_STRING }, { 4, PROTOBUF_C_TYPE_BOOL },
			{ 5, PROTOBUF_C_TYPE_MESSAGE }, { 6, PROTOBUF_C_TYPE_MESSAGE }
		};
		/* indexed by Evt: object, array, string, number, bool, null */
		static const int pick[6] = { 4, 5, 2, 1, 3, 0 };

		chosen = json_wkt_field(d, want[pick[ev]].id, want[pick[ev]].type);
		if (chosen == NULL) {
			fail(b, PROTOBUF_C_JSON_ERROR_UNSUPPORTED,
			     "the descriptor of %s lacks the fields of the well-known type", d->name);
			return PRE_ERROR;
		}
	}
	r = begin_message_value(b, f);
	if (r != BUILDER_OK)
		return PRE_ERROR;
	L = &b->levels[b->depth - 1];
	L->implicit = IMPL_AUTO;
	L->cur_field = chosen;
	L->seen[chosen - L->cur_message->descriptor->fields] = 2;
	if (ev == EVT_NULL) {			/* null_value: the only value it has */
		int32_t zero = 0;

		return store(b, &zero) == BUILDER_OK ? PRE_CONSUMED : PRE_ERROR;
	}
	return PRE_CONTINUE;
}

/* --- Timestamp, Duration, FieldMask: strings --- */

static int
take_digits(const char **p, const char *end, int n, int *out)
{
	int v = 0, i;

	for (i = 0; i < n; i++) {
		if (*p >= end || **p < '0' || **p > '9')
			return 0;
		v = v * 10 + (**p - '0');
		(*p)++;
	}
	*out = v;
	return 1;
}

static int
take_char(const char **p, const char *end, char c)
{
	if (*p >= end || **p != c)
		return 0;
	(*p)++;
	return 1;
}

/* Up to 9 digits after the '.', as nanoseconds. */
static int
take_fraction(const char **p, const char *end, int32_t *nanos)
{
	int k = 0;
	int32_t v = 0;

	while (*p < end && **p >= '0' && **p <= '9') {
		if (k >= 9)
			return 0;
		v = v * 10 + (**p - '0');
		(*p)++;
		k++;
	}
	if (k == 0)
		return 0;
	for (; k < 9; k++)
		v *= 10;
	*nanos = v;
	return 1;
}

static int
days_in_month(int year, int month)
{
	static const int dim[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };

	if (month == 2 && (year % 4 == 0 && (year % 100 != 0 || year % 400 == 0)))
		return 29;
	return dim[month - 1];
}

static BuilderResult
parse_timestamp(Builder *b, const char *s, size_t n, int64_t *secs_out, int32_t *nanos_out)
{
	const char *t = s, *end = s + n;
	int Y, M, D, h, mi, sec;
	int32_t nanos = 0;
	int64_t offset = 0, secs;

	if (!(take_digits(&t, end, 4, &Y) && take_char(&t, end, '-') &&
	      take_digits(&t, end, 2, &M) && take_char(&t, end, '-') &&
	      take_digits(&t, end, 2, &D) && take_char(&t, end, 'T') &&
	      take_digits(&t, end, 2, &h) && take_char(&t, end, ':') &&
	      take_digits(&t, end, 2, &mi) && take_char(&t, end, ':') &&
	      take_digits(&t, end, 2, &sec)))
		return fail(b, PROTOBUF_C_JSON_ERROR_TYPE, "not an RFC 3339 timestamp");
	if (take_char(&t, end, '.') && !take_fraction(&t, end, &nanos))
		return fail(b, PROTOBUF_C_JSON_ERROR_TYPE, "bad fraction in the timestamp");
	if (take_char(&t, end, 'Z')) {
		/* UTC */
	} else if (t < end && (*t == '+' || *t == '-')) {
		int sign = *t++ == '-' ? -1 : 1, oh, om;

		if (!(take_digits(&t, end, 2, &oh) && take_char(&t, end, ':') &&
		      take_digits(&t, end, 2, &om)) || oh > 23 || om > 59)
			return fail(b, PROTOBUF_C_JSON_ERROR_TYPE, "bad time zone in the timestamp");
		offset = sign * (oh * 3600 + om * 60);
	} else {
		return fail(b, PROTOBUF_C_JSON_ERROR_TYPE,
			    "the timestamp needs a time zone (Z or +hh:mm)");
	}
	if (t != end || Y < 1 || M < 1 || M > 12 || D < 1 || D > days_in_month(Y, M) ||
	    h > 23 || mi > 59 || sec > 59)
		return fail(b, PROTOBUF_C_JSON_ERROR_RANGE, "not a valid timestamp");
	secs = json_days_from_civil(Y, (unsigned) M, (unsigned) D) * 86400 +
	       h * 3600 + mi * 60 + sec - offset;
	if (secs < JSON_MIN_TIMESTAMP_SECONDS || secs > JSON_MAX_TIMESTAMP_SECONDS)
		return fail(b, PROTOBUF_C_JSON_ERROR_RANGE, "timestamp out of range");
	*secs_out = secs;
	*nanos_out = nanos;
	return BUILDER_OK;
}

static BuilderResult
parse_duration(Builder *b, const char *s, size_t n, int64_t *secs_out, int32_t *nanos_out)
{
	const char *t = s, *end = s + n;
	int neg = 0, digits = 0;
	int64_t secs = 0;
	int32_t nanos = 0;

	if (t < end && *t == '-') {
		neg = 1;
		t++;
	}
	while (t < end && *t >= '0' && *t <= '9') {
		if (++digits > 12)
			return fail(b, PROTOBUF_C_JSON_ERROR_RANGE, "duration out of range");
		secs = secs * 10 + (*t++ - '0');
	}
	if (digits == 0)
		return fail(b, PROTOBUF_C_JSON_ERROR_TYPE, "not a duration");
	if (take_char(&t, end, '.') && !take_fraction(&t, end, &nanos))
		return fail(b, PROTOBUF_C_JSON_ERROR_TYPE, "bad fraction in the duration");
	if (!take_char(&t, end, 's') || t != end)
		return fail(b, PROTOBUF_C_JSON_ERROR_TYPE, "a duration ends in \"s\"");
	if (secs > JSON_MAX_DURATION_SECONDS)
		return fail(b, PROTOBUF_C_JSON_ERROR_RANGE, "duration out of range");
	if (neg) {
		secs = -secs;
		nanos = -nanos;
	}
	*secs_out = secs;
	*nanos_out = nanos;
	return BUILDER_OK;
}

/* A string (that is in the string pad of the open level, from `start`) that
 * is a whole Timestamp, Duration or FieldMask: make that message, and give
 * the string back to the pad. */
static BuilderResult
wkt_from_string(Builder *b, const ProtobufCFieldDescriptor *f, JsonWkt kind,
		const char *s, size_t n, size_t start)
{
	const ProtobufCMessageDescriptor *d = f->descriptor;
	unsigned k = b->depth - 1;		/* where the string is */
	BuilderResult r;
	Level *L;

	if (kind == WKT_FIELD_MASK) {
		const ProtobufCFieldDescriptor *pf = json_wkt_field(d, 1, PROTOBUF_C_TYPE_STRING);
		size_t i, from = 0;

		if (pf == NULL || !is_repeated(pf))
			return fail(b, PROTOBUF_C_JSON_ERROR_UNSUPPORTED,
				    "the descriptor of %s lacks the fields of the well-known type", d->name);
		r = begin_message_value(b, f);
		if (r != BUILDER_OK)
			return r;
		L = &b->levels[b->depth - 1];
		L->seen[pf - d->fields] = 2;
		L->cur_field = pf;
		L->in_array = true;
		if (n > 0) {
			for (i = 0; i <= n; i++) {
				char *path, *o;
				size_t j;

				if (i < n && s[i] != ',')
					continue;
				/* paths are camelCase in the JSON, snake_case in the message */
				path = (char *) level_alloc(b, k + 1, POOL_STR, (i - from) * 2 + 1);
				if (path == NULL)
					return nomem(b);
				o = path;
				for (j = from; j < i; j++) {
					char c = s[j];

					if (c == '_')
						return fail(b, PROTOBUF_C_JSON_ERROR_TYPE,
							    "field mask paths are camelCase");
					if (c >= 'A' && c <= 'Z') {
						*o++ = '_';
						c = (char) (c - 'A' + 'a');
					}
					*o++ = c;
				}
				*o++ = '\0';
				b->levels[k + 1].str.cur_size -= (i - from) * 2 + 1 - (size_t) (o - path);
				r = store(b, &path);
				if (r != BUILDER_OK)
					return r;
				from = i + 1;
			}
		}
		L = &b->levels[b->depth - 1];
		L->in_array = false;
		L->cur_field = NULL;
	} else {
		const ProtobufCFieldDescriptor *sf = json_wkt_field(d, 1, PROTOBUF_C_TYPE_INT64);
		const ProtobufCFieldDescriptor *nf = json_wkt_field(d, 2, PROTOBUF_C_TYPE_INT32);
		int64_t secs;
		int32_t nanos;

		if (sf == NULL || nf == NULL)
			return fail(b, PROTOBUF_C_JSON_ERROR_UNSUPPORTED,
				    "the descriptor of %s lacks the fields of the well-known type", d->name);
		r = kind == WKT_TIMESTAMP ? parse_timestamp(b, s, n, &secs, &nanos) :
					    parse_duration(b, s, n, &secs, &nanos);
		if (r != BUILDER_OK)
			return r;
		r = begin_message_value(b, f);
		if (r != BUILDER_OK)
			return r;
		L = &b->levels[b->depth - 1];
		memcpy((char *) L->cur_message + sf->offset, &secs, 8);
		memcpy((char *) L->cur_message + nf->offset, &nanos, 4);
	}
	finish_level(b);
	b->levels[k].str.cur_size = start;
	return BUILDER_OK;
}

/* The type that an Any holds (found by the resolver): looked through for
 * Any, once, so that there stays only one descriptor of it. */
static BuilderResult
any_type_for(Builder *b, const ProtobufCMessageDescriptor *ed, AnyType **out)
{
	AnyType *t;
	JsonWkt kind;
	int rc;

	for (t = b->any_types; t != NULL; t = t->next)
		if (t->inner == ed) {
			*out = t;
			return BUILDER_OK;
		}
	rc = scan_any(b, ed);
	if (rc == -1)
		return nomem(b);
	if (rc == -2)
		return fail(b, PROTOBUF_C_JSON_ERROR_UNSUPPORTED,
			    "the type %s has a second descriptor for google.protobuf.Any", ed->name);
	t = b->alloc.alloc(b->alloc.allocator_data, sizeof *t);
	if (t == NULL)
		return nomem(b);
	memset(t, 0, sizeof *t);
	t->inner = ed;
	kind = json_wkt_kind(ed);
	t->use_holder = kind != WKT_NONE && kind != WKT_EMPTY;
	t->fd.name = "value";
	t->fd.id = 1;
	t->fd.label = PROTOBUF_C_LABEL_OPTIONAL;
	t->fd.type = PROTOBUF_C_TYPE_MESSAGE;
	t->fd.offset = sizeof(ProtobufCMessage);
	t->fd.descriptor = ed;
	t->md.magic = PROTOBUF_C__MESSAGE_DESCRIPTOR_MAGIC;
	t->md.name = "the value of an Any";
	t->md.short_name = "value";
	t->md.c_name = "any_value";
	t->md.package_name = "";
	t->md.sizeof_message = PAD_ROUND_UP(sizeof(ProtobufCMessage) + sizeof(void *));
	t->md.n_fields = 1;
	t->md.fields = &t->fd;
	t->next = b->any_types;
	b->any_types = t;
	*out = t;
	return BUILDER_OK;
}

/* ------------------------------------------------------------------ */
/* Any */

/*
 * The members of an Any object are "@type" and then those of the type it
 * names, which is not known before "@type" is read. So the Any is a message of
 * its own (type_url and value), and when "@type" has been read, the events of
 * the rest of the object go to a child builder that makes a message of the
 * type: when the object ends, that message is packed into the string pad of
 * the Any, as its value. The child, which is kept, has pads of its own that
 * are reused like any other, and an Any inside the content makes a child of
 * the child: nothing in the pads of this builder has to be undone.
 *
 * A type that is not an object in JSON (Timestamp, Struct, wrappers...) is
 * {"@type": ..., "value": <its JSON>}: the child then makes a holder message,
 * made up at run time, that has just the one field `value` of the type.
 */

static BuilderResult
any_shape_error(Builder *b, const ProtobufCMessageDescriptor *d)
{
	return fail(b, PROTOBUF_C_JSON_ERROR_UNSUPPORTED,
		    "the descriptor of %s lacks the fields of the well-known type", d->name);
}

/* The open message is an Any. */
static BuilderResult
mark_any(Builder *b)
{
	Level *L = &b->levels[b->depth - 1];
	const ProtobufCMessageDescriptor *d = L->cur_message->descriptor;
	const ProtobufCFieldDescriptor *uf = json_wkt_field(d, 1, PROTOBUF_C_TYPE_STRING);
	const ProtobufCFieldDescriptor *vf = json_wkt_field(d, 2, PROTOBUF_C_TYPE_BYTES);

	if (uf == NULL || vf == NULL || is_repeated(uf) || is_repeated(vf) || is_bd(uf))
		return any_shape_error(b, d);
	L->implicit = IMPL_ANY;
	return BUILDER_OK;
}

static BuilderResult
copy_child_error(Builder *b)
{
	b->error = b->child->error;
	return BUILDER_ERROR;
}

/* Called for each event that goes to the child. */
static BuilderResult
redirect_done(Builder *b, SkipEvent ev, BuilderResult r)
{
	if (r != BUILDER_OK)
		return copy_child_error(b);
	if (ev == EV_OPEN)
		b->redir_depth++;
	else if (ev == EV_CLOSE)
		b->redir_depth--;
	return BUILDER_OK;
}

/* Start the child builder on the object that begins here: its events go to
 * the child until the '}' that matches. `t` is the type of an Any's content
 * (NULL for a message that is stored as binary data). */
static BuilderResult
start_child(Builder *b, const ProtobufCMessageDescriptor *root, const AnyType *t)
{
	BuilderResult r;

	if (b->depth >= b->max_depth)
		return fail(b, PROTOBUF_C_JSON_ERROR_TOO_DEEP, "nested too deeply");
	if (b->child == NULL) {
		BuilderOptions o = { 0 };

		o.flags = b->flags;
		o.min_pad_size = b->min_pad;
		o.allocator = &b->alloc;
		o.resolve = b->resolve;
		o.resolve_data = b->resolve_data;
		b->child = builder_new_internal(root, &o, false);
		if (b->child == NULL)
			return nomem(b);
	}
	b->child->root_desc = root;
	b->child->is_any_child = t != NULL;
	b->child->any_desc = b->any_desc;
	b->child->max_depth = b->max_depth - b->depth;
	r = builder_begin_object(b->child);
	if (r != BUILDER_OK)
		return copy_child_error(b);
	b->redir = true;
	b->special = true;
	b->redir_depth = 0;
	b->redir_type = t;
	b->redir_bd = t == NULL;
	return BUILDER_OK;
}

/* "@type" has been stored: find the type and start the child. */
static BuilderResult
any_type_stored(Builder *b)
{
	Level *L = &b->levels[b->depth - 1];
	const ProtobufCMessageDescriptor *d = L->cur_message->descriptor;
	const ProtobufCFieldDescriptor *uf = json_wkt_field(d, 1, PROTOBUF_C_TYPE_STRING);
	const char *url = *(char **) member(L->cur_message, uf);
	const char *slash = strrchr(url, '/');
	const ProtobufCMessageDescriptor *ed;
	AnyType *t;
	BuilderResult r;
	char shown[56];

	if (slash == NULL || slash[1] == '\0')
		return fail(b, PROTOBUF_C_JSON_ERROR_TYPE, "\"@type\" is not a type URL");
	ed = b->resolve != NULL ? b->resolve(b->resolve_data, slash + 1) : NULL;
	if (ed == NULL)
		return fail(b, PROTOBUF_C_JSON_ERROR_UNSUPPORTED, "the type %s of an Any is not known",
			    printable(slash + 1, strlen(slash + 1), shown, sizeof shown));
	r = any_type_for(b, ed, &t);
	if (r != BUILDER_OK)
		return r;
	return start_child(b, t->use_holder ? &t->md : ed, t);
}

/* The '}' of the Any: the content is complete. Pack it as the value. */
static BuilderResult
any_end(Builder *b)
{
	Builder *c = b->child;
	const AnyType *t = b->redir_type;
	const ProtobufCMessage *inner;
	unsigned k = b->depth - 1;
	const ProtobufCMessageDescriptor *d;
	const ProtobufCFieldDescriptor *vf;
	ProtobufCBinaryData bd;
	size_t size;
	uint8_t *p;
	BuilderResult r;
	Level *L;

	if (builder_end_object(c) != BUILDER_OK)
		return copy_child_error(b);
	inner = builder_root(c);
	if (t != NULL && t->use_holder) {
		inner = *(const ProtobufCMessage **) ((const char *) inner + t->fd.offset);
		if (inner == NULL)
			return fail(b, PROTOBUF_C_JSON_ERROR_TYPE,
				    "an Any of %s needs a \"value\"", t->inner->name);
	}
	size = protobuf_c_message_get_packed_size(inner);
	p = level_alloc(b, k, POOL_STR, size + 1);
	if (p == NULL)
		return nomem(b);
	protobuf_c_message_pack(inner, p);
	p[size] = '\0';
	builder_reset(c);
	b->redir = false;
	b->special = b->skip_on;

	if (b->redir_bd) {		/* a message field that holds binary data: the bytes are its value */
		bd.len = size;
		bd.data = p;
		return store(b, &bd);
	}

	L = &b->levels[k];
	d = L->cur_message->descriptor;
	vf = json_wkt_field(d, 2, PROTOBUF_C_TYPE_BYTES);
	bd.len = size;
	bd.data = p;
	L->seen[vf - d->fields] = 2;
	L->cur_field = vf;
	r = store(b, &bd);
	if (r != BUILDER_OK)
		return r;
	L = &b->levels[k];
	L->implicit = IMPL_NONE;
	finish_level(b);
	return BUILDER_OK;
}

/* ------------------------------------------------------------------ */
/* numbers */

#define MAX_NUMBER_DIGITS	70

/* The length of the JSON number at p, or 0. */
static size_t
lex_number(const char *p, const char *end)
{
	const char *s = p;

	if (p < end && *p == '-')
		p++;
	if (p >= end)
		return 0;
	if (*p == '0') {
		p++;
	} else if (*p >= '1' && *p <= '9') {
		while (p < end && *p >= '0' && *p <= '9')
			p++;
	} else {
		return 0;
	}
	if (p < end && *p == '.') {
		const char *q = ++p;

		while (p < end && *p >= '0' && *p <= '9')
			p++;
		if (p == q)
			return 0;
	}
	if (p < end && (*p == 'e' || *p == 'E')) {
		const char *q;

		p++;
		if (p < end && (*p == '+' || *p == '-'))
			p++;
		q = p;
		while (p < end && *p >= '0' && *p <= '9')
			p++;
		if (p == q)
			return 0;
	}
	return (size_t) (p - s);
}

/* A number that is an integer in value (1e3, 2.0): 0, 1 (out of range) or 2
 * (not integral). */
static int
number_to_integer(const char *t, size_t n, int *neg, uint64_t *mag)
{
	char dig[MAX_NUMBER_DIGITS + 1];
	size_t nd = 0, frac = 0, i = 0, lead;
	long exp = 0;
	int exp_neg = 0;
	long e10;
	uint64_t v = 0;

	*neg = 0;
	if (i < n && t[i] == '-') {
		*neg = 1;
		i++;
	}
	for (; i < n && t[i] >= '0' && t[i] <= '9'; i++) {
		if (nd >= MAX_NUMBER_DIGITS)
			return 1;
		dig[nd++] = t[i];
	}
	if (i < n && t[i] == '.') {
		for (i++; i < n && t[i] >= '0' && t[i] <= '9'; i++) {
			if (nd >= MAX_NUMBER_DIGITS)
				return 1;
			dig[nd++] = t[i];
			frac++;
		}
	}
	if (i < n && (t[i] == 'e' || t[i] == 'E')) {
		i++;
		if (i < n && (t[i] == '+' || t[i] == '-'))
			exp_neg = t[i++] == '-';
		for (; i < n && t[i] >= '0' && t[i] <= '9'; i++) {
			exp = exp * 10 + (t[i] - '0');
			if (exp > 100000)
				exp = 100000;
		}
		if (exp_neg)
			exp = -exp;
	}
	for (lead = 0; lead < nd && dig[lead] == '0'; lead++)
		;
	if (lead == nd) {
		*mag = 0;
		*neg = 0;
		return 0;
	}
	e10 = exp - (long) frac;
	{
		const char *d = dig + lead;
		size_t len = nd - lead;

		if (e10 < 0) {
			size_t drop = (size_t) -e10;

			if (drop > len)
				return 2;
			for (i = len - drop; i < len; i++)
				if (d[i] != '0')
					return 2;
			len -= drop;
		} else if (e10 > 0) {
			if (e10 > 20 || len + (size_t) e10 > 20)
				return 1;
		}
		if (len > 20)
			return 1;
		for (i = 0; i < len + (e10 > 0 ? (size_t) e10 : 0); i++) {
			unsigned digit = i < len ? (unsigned) (d[i] - '0') : 0;

			if (v > (UINT64_MAX - digit) / 10)
				return 1;
			v = v * 10 + digit;
		}
	}
	*mag = v;
	return 0;
}

/* The JSON number at the start of [p, end) if it is a plain integer, in one
 * pass: `-?` and 1 to 19 digits, no leading zero, no fraction or exponent.
 * Its length, or 0. */
static size_t
plain_integer_prefix(const char *p, const char *end, int *neg, uint64_t *mag)
{
	const char *s = p;
	uint64_t v = 0;

	*neg = p < end && *p == '-';
	p += *neg;
	if (p >= end || *p < '0' || *p > '9')
		return 0;
	if (*p == '0') {
		p++;
	} else {
		for (; p < end && *p >= '0' && *p <= '9'; p++) {
			if (p - s - *neg >= 19)
				return 0;
			v = v * 10 + (uint64_t) (*p - '0');
		}
	}
	if (p < end && (*p == '.' || *p == 'e' || *p == 'E'))
		return 0;
	if (v == 0)
		*neg = 0;
	*mag = v;
	return (size_t) (p - s);
}

static bool
text_to_double(const char *t, size_t n, double *out)
{
	char small[64];
	char *tmp = small;
	char *end;
	const char *point;
	size_t i;
	double d;

	if (protobuf_c_text_parse_double_fast(t, n, out))
		return true;
	point = localeconv()->decimal_point;
	if (n >= sizeof small - 8) {
		tmp = malloc(n + 8);
		if (tmp == NULL)
			return false;
	}
	for (i = 0; i < n; i++)		/* the text has '.', which strtod() reads as the locale's point */
		tmp[i] = (t[i] == '.' && point[0] != '\0') ? point[0] : t[i];
	tmp[n] = '\0';
	d = strtod(tmp, &end);
	i = (size_t) (end - tmp);
	if (tmp != small)
		free(tmp);
	if (i != n || isinf(d))
		return false;
	*out = d;
	return true;
}

static bool
is_numeric_type(ProtobufCType type)
{
	return type != PROTOBUF_C_TYPE_BOOL && type != PROTOBUF_C_TYPE_ENUM &&
	       type != PROTOBUF_C_TYPE_STRING && type != PROTOBUF_C_TYPE_BYTES &&
	       type != PROTOBUF_C_TYPE_MESSAGE;
}

COLD static BuilderResult
range_error(Builder *b, const ProtobufCFieldDescriptor *f)
{
	return fail(b, PROTOBUF_C_JSON_ERROR_RANGE, "field %s: number out of range", f->name);
}

/* Convert the integer neg/mag to the type of f into dest (8 bytes). */
static BuilderResult
integer_to_field(Builder *b, const ProtobufCFieldDescriptor *f, int neg, uint64_t mag,
		 void *dest)
{
	ProtobufCType type = f->type;
	bool is_signed = type == PROTOBUF_C_TYPE_INT32 || type == PROTOBUF_C_TYPE_SINT32 ||
			 type == PROTOBUF_C_TYPE_SFIXED32 || type == PROTOBUF_C_TYPE_INT64 ||
			 type == PROTOBUF_C_TYPE_SINT64 || type == PROTOBUF_C_TYPE_SFIXED64 ||
			 type == PROTOBUF_C_TYPE_ENUM;
	bool is_64 = type == PROTOBUF_C_TYPE_INT64 || type == PROTOBUF_C_TYPE_SINT64 ||
		     type == PROTOBUF_C_TYPE_SFIXED64 || type == PROTOBUF_C_TYPE_UINT64 ||
		     type == PROTOBUF_C_TYPE_FIXED64;

	if (is_signed) {
		int64_t v;

		if (neg) {
			if (mag > (uint64_t) INT64_MAX + 1)
				return range_error(b, f);
			v = mag == (uint64_t) INT64_MAX + 1 ? INT64_MIN : -(int64_t) mag;
		} else {
			if (mag > (uint64_t) INT64_MAX)
				return range_error(b, f);
			v = (int64_t) mag;
		}
		if (is_64) {
			memcpy(dest, &v, 8);
		} else {
			int32_t v32;

			if (v < INT32_MIN || v > INT32_MAX)
				return range_error(b, f);
			v32 = (int32_t) v;
			memcpy(dest, &v32, 4);
		}
	} else {
		if (neg)
			return range_error(b, f);
		if (is_64) {
			memcpy(dest, &mag, 8);
		} else {
			uint32_t v32;

			if (mag > UINT32_MAX)
				return range_error(b, f);
			v32 = (uint32_t) mag;
			memcpy(dest, &v32, 4);
		}
	}
	return BUILDER_OK;
}

static BuilderResult
unknown_enum(Builder *b, const ProtobufCFieldDescriptor *f)
{
	if (b->flags & PROTOBUF_C_JSON_PARSER_IGNORE_UNKNOWN_ENUM_VALUES)
		return ignore_value(b);
	return fail(b, PROTOBUF_C_JSON_ERROR_UNKNOWN_ENUM, "field %s: unknown enum value",
		    f->name);
}

static bool
enum_is_closed(const ProtobufCEnumDescriptor *e)
{
	const ProtobufCFeatures *ft = e->features;

	return ft != NULL &&
	       ft->struct_size >= offsetof(ProtobufCFeatures, enum_type) + 1 &&
	       ft->enum_type == PROTOBUF_C_ENUM_TYPE_CLOSED;
}

/* Store the number in t (a JSON number, whole, either from a number or from
 * a string) as the value of the current field f, whose type is numeric or an
 * enum. */
static BuilderResult
store_number_text(Builder *b, const ProtobufCFieldDescriptor *f, const char *t, size_t n)
{
	union { int64_t i; uint64_t u; double d; float fl; int32_t i32; } v;
	ProtobufCType type = f->type;

	v.u = 0;
	if (type == PROTOBUF_C_TYPE_FLOAT || type == PROTOBUF_C_TYPE_DOUBLE) {
		double d;

		if (n == 0)
			goto not_number;
		if (protobuf_c_text_parse_double_prefix(t, t + n, &d) != n) {
			if (lex_number(t, t + n) != n)
				goto not_number;
			if (!text_to_double(t, n, &d))
				return range_error(b, f);
		}
		if (type == PROTOBUF_C_TYPE_FLOAT) {
			if (d > (double) FLT_MAX || d < -(double) FLT_MAX)
				return range_error(b, f);
			v.fl = (float) d;
		} else {
			v.d = d;
		}
	} else {
		int neg;
		uint64_t mag;

		if (plain_integer_prefix(t, t + n, &neg, &mag) != n || n == 0) {
			int rc;

			if (n == 0 || lex_number(t, t + n) != n)
				goto not_number;
			rc = number_to_integer(t, n, &neg, &mag);
			if (rc == 2)
				return fail(b, PROTOBUF_C_JSON_ERROR_RANGE,
					    "field %s: not an integer", f->name);
			if (rc == 1)
				return range_error(b, f);
		}
		{
			BuilderResult r = integer_to_field(b, f, neg, mag, &v);

			if (r != BUILDER_OK)
				return r;
		}
		if (type == PROTOBUF_C_TYPE_ENUM) {
			const ProtobufCEnumDescriptor *e = f->descriptor;

			if (e != NULL && enum_is_closed(e) &&
			    protobuf_c_enum_descriptor_get_value(e, v.i32) == NULL)
				return unknown_enum(b, f);
		}
	}
	return store(b, &v);
not_number:
	return fail(b, PROTOBUF_C_JSON_ERROR_TYPE, "field %s: not a number", f->name);
}

/* A number, in the pieces the input has it in. */
BuilderResult
builder_append_number(Builder *b, const char *bytes, size_t len, bool starting, bool done)
{
	const ProtobufCFieldDescriptor *f;
	const char *t;
	size_t n;

	SKIPPING(b, EV_PIECE, done, builder_append_number(b->child, bytes, len, starting, done));
	if (starting) {
		switch (wkt_prelude(b, EVT_NUMBER)) {
		case PRE_ERROR: return BUILDER_ERROR;
		case PRE_CONSUMED: return BUILDER_OK;
		case PRE_CONTINUE: break;
		}
	}
	if (starting && done) {
		t = bytes;
		n = len;
	} else {
		Move mv;
		uint8_t *p;

		if (starting)
			b->tmp.cur_size = 0;
		p = pad_alloc(b, &b->tmp, len, &mv);
		if (p == NULL)
			return nomem(b);
		memcpy(p, bytes, len);
		if (!done)
			return BUILDER_OK;
		t = (const char *) b->tmp.data;
		n = b->tmp.cur_size;
	}
	f = value_field(b);
	if (f == NULL)
		return BUILDER_ERROR;
	if (f->type != PROTOBUF_C_TYPE_ENUM && !is_numeric_type(f->type))
		return fail(b, PROTOBUF_C_JSON_ERROR_TYPE, "field %s: a number is not expected",
			    f->name);
	{
		BuilderResult r = store_number_text(b, f, t, n);

		b->tmp.cur_size = 0;
		return r;
	}
}

/* A number that the lexer has read: the usual case is an element of an array of
 * numbers, with room in the pad, stored from the digits the lexer has summed,
 * with none of the checks that only a first or odd value needs. Anything else
 * (including an error) takes the way of builder_append_number(). */
BuilderResult
builder_append_number_scanned(Builder *b, const char *bytes, size_t len, const BuilderNumber *n)
{
	SKIPPING(b, EV_PIECE, true, builder_append_number_scanned(b->child, bytes, len, n));
	if (n->usable && b->depth > 0 && !b->done) {
		Level *L = &b->levels[b->depth - 1];
		const ProtobufCFieldDescriptor *f = L->cur_field;

		if (f != NULL && L->in_array == is_repeated(f) && L->implicit == IMPL_NONE) {
			union { int64_t i; uint64_t u; double d; float fl; int32_t i32; uint32_t u32; } v;
			ProtobufCType type = f->type;
			bool ok = false;

			v.u = 0;
			if (type == PROTOBUF_C_TYPE_DOUBLE) {
				ok = protobuf_c_text_decimal_to_double(n->w, n->e10, n->neg, &v.d) != 0;
			} else if (type == PROTOBUF_C_TYPE_FLOAT) {
				double d;

				ok = protobuf_c_text_decimal_to_double(n->w, n->e10, n->neg, &d) != 0 &&
				     d <= (double) FLT_MAX && d >= -(double) FLT_MAX;
				if (ok)
					v.fl = (float) d;
			} else if (n->is_integer && type != PROTOBUF_C_TYPE_ENUM && is_numeric_type(type)) {
				ok = integer_to_field(b, f, n->neg && n->w != 0, n->w, &v) == BUILDER_OK;
			}
			if (ok) {
				if (L->in_array && L->repeated.cur_size + 8 <= L->repeated.allocated &&
				    *count_of(L->cur_message, f) != 0) {
					size_t es = elt_size(f);

					copy_elt(L->repeated.data + L->repeated.cur_size, &v, es);
					L->repeated.cur_size += es;
					(*count_of(L->cur_message, f))++;
					return BUILDER_OK;
				}
				return store(b, &v);
			}
		}
	}
	return builder_append_number(b, bytes, len, true, true);
}

/* ------------------------------------------------------------------ */
/* strings: escapes, base64, and the strings that are really something else */

static int
hex4(const char *p)
{
	int v = 0, i;

	for (i = 0; i < 4; i++) {
		char c = p[i];

		v <<= 4;
		if (c >= '0' && c <= '9')
			v |= c - '0';
		else if (c >= 'a' && c <= 'f')
			v |= c - 'a' + 10;
		else if (c >= 'A' && c <= 'F')
			v |= c - 'A' + 10;
		else
			return -1;
	}
	return v;
}

static size_t
put_utf8(char *out, unsigned cp)
{
	if (cp < 0x80) {
		out[0] = (char) cp;
		return 1;
	}
	if (cp < 0x800) {
		out[0] = (char) (0xC0 | (cp >> 6));
		out[1] = (char) (0x80 | (cp & 63));
		return 2;
	}
	if (cp < 0x10000) {
		out[0] = (char) (0xE0 | (cp >> 12));
		out[1] = (char) (0x80 | ((cp >> 6) & 63));
		out[2] = (char) (0x80 | (cp & 63));
		return 3;
	}
	out[0] = (char) (0xF0 | (cp >> 18));
	out[1] = (char) (0x80 | ((cp >> 12) & 63));
	out[2] = (char) (0x80 | ((cp >> 6) & 63));
	out[3] = (char) (0x80 | (cp & 63));
	return 4;
}

/* Decode the escapes of s[0..n) where it is. The result is never longer (a
 * \uXXXX is 6 bytes and gives at most 3; a pair is 12 and gives 4), so the
 * buffer never has to grow. Returns the new length, or (size_t) -1 for a bad
 * escape, (size_t) -2 for an unpaired surrogate. */
static size_t
unescape(char *s, size_t n)
{
	size_t r = 0, w = 0;

	while (r < n) {
		char c = s[r++];

		if (c != '\\') {
			s[w++] = c;
			continue;
		}
		if (r >= n)
			return (size_t) -1;
		c = s[r++];
		switch (c) {
		case 'b': s[w++] = '\b'; break;
		case 'f': s[w++] = '\f'; break;
		case 'n': s[w++] = '\n'; break;
		case 'r': s[w++] = '\r'; break;
		case 't': s[w++] = '\t'; break;
		case '"': case '\\': case '/': s[w++] = c; break;
		case 'u': {
			unsigned cp;
			int h;

			if (n - r < 4 || (h = hex4(s + r)) < 0)
				return (size_t) -1;
			cp = (unsigned) h;
			r += 4;
			if (cp >= 0xD800 && cp < 0xDC00) {
				int lo;

				if (n - r < 6 || s[r] != '\\' || s[r + 1] != 'u' ||
				    (lo = hex4(s + r + 2)) < 0 || lo < 0xDC00 || lo > 0xDFFF)
					return (size_t) -2;
				r += 6;
				cp = 0x10000 + ((cp - 0xD800) << 10) + ((unsigned) lo - 0xDC00);
			} else if (cp >= 0xDC00 && cp <= 0xDFFF) {
				return (size_t) -2;
			}
			w += put_utf8(s + w, cp);
			break;
		}
		default:
			return (size_t) -1;
		}
	}
	return w;
}

/* The value of a base64 digit (standard and URL-safe alphabets), -1 if none. */
static const int8_t b64_table[256] = {
	-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
	-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
	-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 62, -1, 62, -1, 63,
	52, 53, 54, 55, 56, 57, 58, 59, 60, 61, -1, -1, -1, -1, -1, -1,
	-1,  0,  1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14,
	15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, -1, -1, -1, -1, 63,
	-1, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40,
	41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, -1, -1, -1, -1, -1,
	-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
	-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
	-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
	-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
	-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
	-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
	-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
	-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
};

#define b64_value(c) ((int) b64_table[(unsigned char) (c)])

/* Decode standard or URL-safe base64, padded or not, in place (the output
 * is always shorter than the input, and each group of 4 is read before its
 * 3 are written). The new length, or -1. */
static long
base64_decode_in_place(uint8_t *s, size_t n)
{
	size_t o = 0, i = 0, pad = 0;

	while (n > 0 && s[n - 1] == '=' && pad < 3) {
		n--;
		pad++;
	}
	if (n % 4 == 1 || (pad > 0 && (n + pad) % 4 != 0))
		return -1;
	while (i + 4 <= n) {
		int a = b64_value(s[i]), c1 = b64_value(s[i + 1]);
		int c2 = b64_value(s[i + 2]), d = b64_value(s[i + 3]);

		if ((a | c1 | c2 | d) < 0)
			return -1;
		s[o] = (uint8_t) ((a << 2) | (c1 >> 4));
		s[o + 1] = (uint8_t) ((c1 << 4) | (c2 >> 2));
		s[o + 2] = (uint8_t) ((c2 << 6) | d);
		o += 3;
		i += 4;
	}
	if (n - i == 2) {
		int a = b64_value(s[i]), c1 = b64_value(s[i + 1]);

		if (a < 0 || c1 < 0 || (c1 & 15) != 0)
			return -1;
		s[o++] = (uint8_t) ((a << 2) | (c1 >> 4));
	} else if (n - i == 3) {
		int a = b64_value(s[i]), c1 = b64_value(s[i + 1]), c2 = b64_value(s[i + 2]);

		if (a < 0 || c1 < 0 || c2 < 0 || (c2 & 3) != 0)
			return -1;
		s[o++] = (uint8_t) ((a << 2) | (c1 >> 4));
		s[o++] = (uint8_t) ((c1 << 4) | (c2 >> 2));
	}
	return (long) o;
}

static bool
field_checks_utf8(const ProtobufCFieldDescriptor *f)
{
	const ProtobufCFeatures *ft = f->features;

	if (ft == NULL ||
	    ft->struct_size < offsetof(ProtobufCFeatures, utf8_validation) + 1)
		return true;
	return ft->utf8_validation != PROTOBUF_C_UTF8_VALIDATION_NONE;
}

/* A string, as the lexer found it between the quotes: the escapes are still
 * in it, and the pieces may be any length. It goes to the end of the string
 * pad of the level, where it is converted in place at the end, as what the
 * field needs: text, bytes (base64), a number, an enum name. What it shrinks
 * to is given back to the pad, since nothing was added after it. */
SLOW static BuilderResult
string_slow(Builder *b, const char *bytes, size_t len, bool starting, bool done, unsigned sflags)
{
	bool escaped = (sflags & BSTR_ESCAPED) != 0;
	const ProtobufCFieldDescriptor *f;
	unsigned k;
	Level *L;
	uint8_t *p;
	char *s;
	size_t n, start;

	SKIPPING(b, EV_PIECE, done, builder_append_string(b->child, bytes, len, starting, done, sflags));
	if (starting) {
		switch (wkt_prelude(b, EVT_STRING)) {
		case PRE_ERROR: return BUILDER_ERROR;
		case PRE_CONSUMED: return BUILDER_OK;
		case PRE_CONTINUE: break;
		}
	}
	f = value_field(b);
	if (f == NULL)
		return BUILDER_ERROR;
	if (f->type == PROTOBUF_C_TYPE_MESSAGE) {
		JsonWkt kind = json_wkt_kind(f->descriptor);

		if (is_bd(f) || (kind != WKT_TIMESTAMP && kind != WKT_DURATION && kind != WKT_FIELD_MASK))
			return wrong_type(b, f);
	}
	k = b->depth - 1;
	L = &b->levels[k];
	if (starting)
		L->str_start = L->str.cur_size;

	/* (a NUL after the text, always: a value of length 0 still points into the
	 * pad, which is how the move code knows its pointer) */
	p = level_alloc(b, k, POOL_STR, len + (done ? 1 : 0));
	if (p == NULL)
		return nomem(b);
	memcpy(p, bytes, len);
	if (!done)
		return BUILDER_OK;
	p[len] = '\0';

	L = &b->levels[k];
	start = L->str_start;
	s = (char *) L->str.data + start;
	n = L->str.cur_size - 1 - start;
	/* (the lexer does not let a control character through, so a NUL in the text
	 * can only come from an escape) */
	if (escaped) {
		size_t m = unescape(s, n);

		if (m == (size_t) -2)
			return fail(b, PROTOBUF_C_JSON_ERROR_UTF8, "field %s: unpaired surrogate", f->name);
		if (m == (size_t) -1)
			return fail(b, PROTOBUF_C_JSON_ERROR_SYNTAX, "field %s: bad escape in a string", f->name);
		n = m;
		s[n] = '\0';
		L->str.cur_size = start + n + 1;
	}

	switch (f->type) {
	case PROTOBUF_C_TYPE_MESSAGE:
		return wkt_from_string(b, f, json_wkt_kind(f->descriptor), s, n, start);
	case PROTOBUF_C_TYPE_STRING:
		/* (With BSTR_ASCII the text is valid UTF-8 even if there were escapes: what an
		 * escape gives is a whole character, or unescape() has failed for a lone surrogate.) */
		if (!is_bd(f) && escaped && memchr(s, '\0', n) != NULL)
			return fail(b, PROTOBUF_C_JSON_ERROR_UTF8, "field %s: NUL in a string", f->name);
		if (field_checks_utf8(f) && !(sflags & BSTR_ASCII) && !protobuf_c_validate_utf8(n, s))
			return fail(b, PROTOBUF_C_JSON_ERROR_UTF8, "field %s: invalid UTF-8", f->name);
		if (is_bd(f)) {
			ProtobufCBinaryData bd;

			bd.len = n;
			bd.data = (uint8_t *) s;
			return store(b, &bd);
		}
		{
			BuilderResult r = store(b, &s);

			/* the "@type" of an Any: the rest of the object is of that type */
			if (r == BUILDER_OK && b->levels[k].implicit == IMPL_ANY)
				return any_type_stored(b);
			return r;
		}
	case PROTOBUF_C_TYPE_BYTES: {
		ProtobufCBinaryData bd;
		long m = base64_decode_in_place((uint8_t *) s, n);

		if (m < 0)
			return fail(b, PROTOBUF_C_JSON_ERROR_BASE64, "field %s: invalid base64", f->name);
		s[m] = '\0';
		L->str.cur_size = start + (size_t) m + 1;
		bd.len = (size_t) m;
		bd.data = (uint8_t *) s;
		return store(b, &bd);
	}
	case PROTOBUF_C_TYPE_ENUM: {
		const ProtobufCEnumDescriptor *e = f->descriptor;
		const ProtobufCEnumValue *ev =
			e != NULL ? protobuf_c_enum_descriptor_get_value_by_name(e, s) : NULL;

		L->str.cur_size = start;
		if (ev == NULL)
			return unknown_enum(b, f);
		return store(b, &ev->value);
	}
	case PROTOBUF_C_TYPE_BOOL: {
		protobuf_c_boolean v;

		/* only as the key of a map */
		if (L->implicit != IMPL_ENTRY || L->entry_stage != 0)
			return wrong_type(b, f);
		if (strcmp(s, "true") == 0)
			v = 1;
		else if (strcmp(s, "false") == 0)
			v = 0;
		else
			return fail(b, PROTOBUF_C_JSON_ERROR_TYPE, "field %s: true or false is expected", f->name);
		L->str.cur_size = start;
		return store(b, &v);
	}
	default: {			/* a number in a string */
		BuilderResult r;

		if ((f->type == PROTOBUF_C_TYPE_FLOAT || f->type == PROTOBUF_C_TYPE_DOUBLE) &&
		    !(n > 0 && lex_number(s, s + n) == n)) {
			union { float fl; double d; } v;

			if (strcmp(s, "NaN") == 0)
				v.d = NAN;
			else if (strcmp(s, "Infinity") == 0)
				v.d = INFINITY;
			else if (strcmp(s, "-Infinity") == 0)
				v.d = -INFINITY;
			else
				return fail(b, PROTOBUF_C_JSON_ERROR_TYPE,
					    "field %s: not a number", f->name);
			if (f->type == PROTOBUF_C_TYPE_FLOAT)
				v.fl = (float) v.d;
			L->str.cur_size = start;
			return store(b, &v);
		}
		r = store_number_text(b, f, s, n);
		L->str.cur_size = start;
		return r;
	}
	}
}

/* ------------------------------------------------------------------ */
/* objects and arrays */

static BuilderResult
ensure_level(Builder *b, unsigned k)
{
	if (k >= b->n_levels) {
		unsigned n = b->n_levels ? b->n_levels * 2 : 8;
		Level *nl;

		if (n <= k)
			n = k + 1;
		nl = b->alloc.alloc(b->alloc.allocator_data, n * sizeof *nl);
		if (nl == NULL)
			return nomem(b);
		memset(nl, 0, n * sizeof *nl);
		if (b->n_levels > 0)
			memcpy(nl, b->levels, b->n_levels * sizeof *nl);
		b_free(b, b->levels, b->n_levels * sizeof *b->levels);
		b->levels = nl;
		b->n_levels = n;
	}
	return BUILDER_OK;
}

/* Open a message of type d as the value of f (a field of the open message,
 * or NULL for the root), and make it the open one. */
static BuilderResult
push_message(Builder *b, const ProtobufCMessageDescriptor *d,
	     const ProtobufCFieldDescriptor *f)
{
	unsigned k = b->depth;
	ProtobufCMessage *m;
	Level *L;
	BuilderResult r;

	if (k >= b->max_depth)
		return fail(b, PROTOBUF_C_JSON_ERROR_TOO_DEEP, "nested too deeply");
	r = ensure_level(b, k);
	if (r != BUILDER_OK)
		return r;
	if (d == NULL || (d->n_fields > 0 && d->fields[0].name == NULL))
		return fail(b, PROTOBUF_C_JSON_ERROR_UNSUPPORTED,
			    "message descriptor without field names");

	m = (ProtobufCMessage *) level_alloc(b, k, POOL_MESSAGES, PAD_ROUND_UP(d->sizeof_message));
	if (m == NULL)
		return nomem(b);
	protobuf_c_message_init(d, m);

	L = &b->levels[k];
	if (L->seen_cap < d->n_fields) {
		size_t cap = d->n_fields < 16 ? 16 : d->n_fields;
		uint8_t *s = b->alloc.alloc(b->alloc.allocator_data, cap);

		if (s == NULL)
			return nomem(b);
		b_free(b, L->seen, L->seen_cap);
		L->seen = s;
		L->seen_cap = cap;
	}
	memset(L->seen, 0, L->seen_cap);
	L->cur_message = m;
	L->cur_field = NULL;
	L->in_array = false;
	L->in_map = false;
	L->implicit = IMPL_NONE;
	L->entry_stage = 0;
	L->next_field = 0;

	/* link it into the parent (this may move the parent's arrays, which is
	 * fine: the message itself is in a pad of its own level) */
	if (k > 0) {
		Level *P = &b->levels[k - 1];

		if (is_repeated(f)) {
			r = push_element(b, k - 1, f, &m);
			if (r != BUILDER_OK)
				return r;
		} else {
			*(ProtobufCMessage **) member(P->cur_message, f) = m;
			mark_present(P->cur_message, f);
			P->cur_field = NULL;
		}
	}
	b->depth++;
	return BUILDER_OK;
}

BuilderResult
builder_begin_object(Builder *b)
{
	const ProtobufCFieldDescriptor *f;
	Level *P;

	SKIPPING(b, EV_OPEN, false, builder_begin_object(b->child));
	if (b->done)
		return fail(b, PROTOBUF_C_JSON_ERROR_SYNTAX, "a second root object");
	if (b->depth == 0) {
		BuilderResult r = push_message(b, b->root_desc, NULL);

		if (r == BUILDER_OK && b->root_desc == b->any_desc)
			r = mark_any(b);
		else if (r == BUILDER_OK && json_wkt_kind(b->root_desc) == WKT_STRUCT)
			r = open_struct(b);
		return r;
	}
	switch (wkt_prelude(b, EVT_OBJECT)) {
	case PRE_ERROR: return BUILDER_ERROR;
	case PRE_CONSUMED: return BUILDER_OK;
	case PRE_CONTINUE: break;
	}
	P = &b->levels[b->depth - 1];
	f = P->cur_field;
	if (f != NULL && (f->flags & PROTOBUF_C_FIELD_FLAG_MAP) && is_repeated(f) &&
	    !P->in_array && !P->in_map) {
		P->in_map = true;		/* the names are the keys of entries */
		return BUILDER_OK;
	}
	f = value_field(b);
	if (f == NULL)
		return BUILDER_ERROR;
	if (f->type != PROTOBUF_C_TYPE_MESSAGE)
		return wrong_type(b, f);
	if (is_bd(f)) {			/* a message stored as binary data: built by the child, then packed */
		if (!json_wkt_is_object(json_wkt_kind(f->descriptor)))
			return fail(b, PROTOBUF_C_JSON_ERROR_UNSUPPORTED,
				    "field %s: a message stored as binary data, that is not a JSON object", f->name);
		return start_child(b, f->descriptor, NULL);
	}
	{
		JsonWkt kind = json_wkt_kind(f->descriptor);
		BuilderResult r;

		if (kind == WKT_TIMESTAMP || kind == WKT_DURATION ||
		    kind == WKT_FIELD_MASK || kind == WKT_LIST_VALUE)
			return fail(b, PROTOBUF_C_JSON_ERROR_TYPE, "field %s: not an object", f->name);
		r = begin_message_value(b, f);
		if (r != BUILDER_OK)
			return r;
		if (f->descriptor == b->any_desc)
			return mark_any(b);
		if (kind == WKT_ANY)		/* another descriptor of it: scan_any() prevents this */
			return fail(b, PROTOBUF_C_JSON_ERROR_UNSUPPORTED, "field %s: unexpected Any", f->name);
		if (kind == WKT_STRUCT)
			r = open_struct(b);
		return r;
	}
}

BuilderResult
builder_end_object(Builder *b)
{
	Level *L;
	const ProtobufCMessageDescriptor *d;
	unsigned i;

	if (b->redir && b->redir_depth == 0)		/* the Any's own '}' */
		return any_end(b);
	SKIPPING(b, EV_CLOSE, false, builder_end_object(b->child));
	if (b->depth == 0)
		return fail(b, PROTOBUF_C_JSON_ERROR_SYNTAX, "'}' outside of an object");
	L = &b->levels[b->depth - 1];
	if (L->in_map) {			/* the end of a map, not of a message */
		L->in_map = false;
		L->cur_field = NULL;
		if (L->implicit == IMPL_STRUCT) {
			L->implicit = IMPL_NONE;
			finish_level(b);
		}
		return BUILDER_OK;
	}
	if (L->cur_field != NULL || L->in_array)
		return fail(b, PROTOBUF_C_JSON_ERROR_SYNTAX, "'}' where a value is expected");
	d = L->cur_message->descriptor;
	for (i = 0; i < d->n_fields; i++)
		if (d->fields[i].label == PROTOBUF_C_LABEL_REQUIRED && L->seen[i] != 2)
			return fail(b, PROTOBUF_C_JSON_ERROR_REQUIRED,
				    "required field %s of %s is missing",
				    d->fields[i].name, d->name);
	finish_level(b);		/* (and it may have been the value of a map entry) */
	return BUILDER_OK;
}

BuilderResult
builder_begin_array(Builder *b)
{
	Level *L;

	SKIPPING(b, EV_OPEN, false, builder_begin_array(b->child));
	if (b->depth == 0)
		return fail(b, PROTOBUF_C_JSON_ERROR_SYNTAX, "an array outside of an object");
	switch (wkt_prelude(b, EVT_ARRAY)) {
	case PRE_ERROR: return BUILDER_ERROR;
	case PRE_CONSUMED: return BUILDER_OK;
	case PRE_CONTINUE: break;
	}
	L = &b->levels[b->depth - 1];
	if (cur_wkt(L) == WKT_LIST_VALUE) {	/* a ListValue is the [] */
		const ProtobufCFieldDescriptor *lf = L->cur_field, *vf;
		BuilderResult r = begin_message_value(b, lf);

		if (r != BUILDER_OK)
			return r;
		L = &b->levels[b->depth - 1];
		vf = json_wkt_field(L->cur_message->descriptor, 1, PROTOBUF_C_TYPE_MESSAGE);
		if (vf == NULL || !is_repeated(vf))
			return fail(b, PROTOBUF_C_JSON_ERROR_UNSUPPORTED,
				    "the descriptor of %s lacks the fields of the well-known type",
				    L->cur_message->descriptor->name);
		L->seen[vf - L->cur_message->descriptor->fields] = 2;
		L->cur_field = vf;
		L->in_array = true;
		L->implicit = IMPL_LIST;
		return BUILDER_OK;
	}
	if (L->cur_field == NULL)
		return fail(b, PROTOBUF_C_JSON_ERROR_SYNTAX, "an array where a field name is expected");
	if (!is_repeated(L->cur_field) || (L->cur_field->flags & PROTOBUF_C_FIELD_FLAG_MAP))
		return fail(b, PROTOBUF_C_JSON_ERROR_TYPE, "field %s: not an array",
			    L->cur_field->name);
	if (L->in_array)
		return fail(b, PROTOBUF_C_JSON_ERROR_SYNTAX, "an array in an array");
	L->in_array = true;
	return BUILDER_OK;
}

BuilderResult
builder_end_array(Builder *b)
{
	Level *L;

	SKIPPING(b, EV_CLOSE, false, builder_end_array(b->child));
	if (b->depth == 0 || !b->levels[b->depth - 1].in_array)
		return fail(b, PROTOBUF_C_JSON_ERROR_SYNTAX, "']' outside of an array");
	L = &b->levels[b->depth - 1];
	L->in_array = false;
	L->cur_field = NULL;
	if (L->implicit == IMPL_LIST) {
		L->implicit = IMPL_NONE;
		finish_level(b);
	}
	return BUILDER_OK;
}

/* ------------------------------------------------------------------ */
/* field names */

static bool
camel_matches(const char *name, const char *key, size_t klen)
{
	size_t k = 0;
	bool up = false;

	for (; *name != '\0'; name++) {
		char c = *name;

		if (c == '_') {
			up = true;
			continue;
		}
		if (up && c >= 'a' && c <= 'z')
			c = (char) (c - 'a' + 'A');
		up = false;
		if (k >= klen || key[k++] != c)
			return false;
	}
	return k == klen;
}

static int
name_compare(const char *name, const char *key, size_t klen)
{
	int c = strncmp(name, key, klen);

	if (c != 0)
		return c;
	return name[klen] == '\0' ? 0 : 1;
}

/* Does the descriptor have the fields sorted by JSON name (code generated by
 * a recent protoc-gen-c)? */
static bool
has_json_index(const ProtobufCMessageDescriptor *desc)
{
	const ProtobufCMessageDescriptorAux *aux = desc->aux;

	return aux != NULL &&
	       aux->struct_size >= offsetof(ProtobufCMessageDescriptorAux, fields_sorted_by_json_name) +
				   sizeof aux->fields_sorted_by_json_name &&
	       aux->fields_sorted_by_json_name != NULL;
}

/* A field by its JSON name, or the name as in the .proto. */
static const ProtobufCFieldDescriptor *
find_field(const ProtobufCMessageDescriptor *desc, const char *key, size_t klen)
{
	unsigned i;
	bool indexed = has_json_index(desc);

	if (indexed) {		/* the usual name first: a binary search, with the length known */
		const ProtobufCFieldDescriptor *f =
			protobuf_c_message_descriptor_get_field_by_json_name(desc, key, klen);

		if (f != NULL)
			return f;
	}
	if (memchr(key, '\0', klen) != NULL)	/* no field name has a NUL */
		return NULL;
	if (desc->fields_sorted_by_name != NULL) {
		unsigned lo = 0, hi = desc->n_fields;

		while (lo < hi) {
			unsigned mid = lo + (hi - lo) / 2;
			const ProtobufCFieldDescriptor *f =
				desc->fields + desc->fields_sorted_by_name[mid];
			int c = name_compare(f->name, key, klen);

			if (c == 0)
				return f;
			if (c < 0)
				lo = mid + 1;
			else
				hi = mid;
		}
	} else {
		for (i = 0; i < desc->n_fields; i++)
			if (name_compare(desc->fields[i].name, key, klen) == 0)
				return desc->fields + i;
	}
	if (indexed)		/* every JSON name was in the index */
		return NULL;
	for (i = 0; i < desc->n_fields; i++) {
		const ProtobufCFieldDescriptor *f = desc->fields + i;

		if (f->json_name != NULL) {
			if (strlen(f->json_name) == klen && memcmp(f->json_name, key, klen) == 0)
				return f;
		} else if (camel_matches(f->name, key, klen)) {
			return f;
		}
	}
	return NULL;
}

/* Copy n bytes; inline for the small sizes (the call through the dylib stub
 * costs more than the copy). */
static inline void
copy_small(void *to, const void *from, size_t n)
{
	char *t = to;
	const char *s = from;

	if (n > 16) {
		memcpy(to, from, n);
	} else if (n >= 8) {
		uint64_t a, c;

		memcpy(&a, s, 8);
		memcpy(&c, s + n - 8, 8);
		memcpy(t, &a, 8);
		memcpy(t + n - 8, &c, 8);
	} else if (n >= 4) {
		uint32_t a, c;

		memcpy(&a, s, 4);
		memcpy(&c, s + n - 4, 4);
		memcpy(t, &a, 4);
		memcpy(t + n - 4, &c, 4);
	} else if (n > 0) {
		char c0 = s[0], c1 = s[n >> 1], c2 = s[n - 1];

		t[0] = c0;
		t[n >> 1] = c1;
		t[n - 1] = c2;
	}
}

/* Is the NUL terminated `name` the same as the klen bytes of `key`? (A loop,
 * for the names are short, and it is no call.) */
static inline bool
name_eq(const char *name, const char *key, size_t klen)
{
	size_t i;

	for (i = 0; i < klen; i++)
		if (name[i] == '\0' || name[i] != key[i])
			return false;
	return name[klen] == '\0';
}

/* Is `key` the name of f, as in the .proto or as its JSON name? */
static inline bool
field_matches(const ProtobufCFieldDescriptor *f, const char *key, size_t klen)
{
	if (name_eq(f->name, key, klen))
		return true;
	if (f->json_name != NULL)
		return name_eq(f->json_name, key, klen);
	return camel_matches(f->name, key, klen);
}

/* A name for a message, printable, shortened. */
static const char *
printable(const char *s, size_t n, char *out, size_t cap)
{
	size_t i, o = 0;

	for (i = 0; i < n && o + 4 < cap; i++)
		out[o++] = (s[i] >= 0x20 && s[i] < 0x7f && s[i] != '"') ? s[i] : '?';
	if (i < n) {
		out[o++] = '.';
		out[o++] = '.';
		out[o++] = '.';
	}
	out[o] = '\0';
	return out;
}

static const ProtobufCFieldDescriptor *
entry_field(const ProtobufCMessageDescriptor *entry, uint32_t id)
{
	unsigned i;

	for (i = 0; i < entry->n_fields; i++)
		if (entry->fields[i].id == id)
			return &entry->fields[i];
	return NULL;
}

/* A member name inside a map: starts an entry, whose key is the name. */
static BuilderResult
map_key(Builder *b, const char *name, size_t nlen, bool escaped)
{
	Level *P = &b->levels[b->depth - 1];
	const ProtobufCFieldDescriptor *mf = P->cur_field;
	const ProtobufCMessageDescriptor *ed = mf->descriptor;
	const ProtobufCFieldDescriptor *kf = ed ? entry_field(ed, 1) : NULL;
	const ProtobufCFieldDescriptor *vf = ed ? entry_field(ed, 2) : NULL;
	Level *E;
	BuilderResult r;

	if (kf == NULL || vf == NULL || is_repeated(kf) || is_repeated(vf))
		return fail(b, PROTOBUF_C_JSON_ERROR_UNSUPPORTED,
			    "field %s: not shaped like a map", mf->name);
	r = push_message(b, ed, mf);
	if (r != BUILDER_OK)
		return r;
	E = &b->levels[b->depth - 1];
	E->implicit = IMPL_ENTRY;
	E->entry_stage = 0;
	E->cur_field = kf;
	E->seen[kf - ed->fields] = 2;
	E->seen[vf - ed->fields] = 2;
	/* the key goes the way of any string: the name still has its escapes */
	r = builder_append_string(b, name, nlen, true, true, escaped ? BSTR_ESCAPED : 0);
	if (r != BUILDER_OK)
		return r;
	E = &b->levels[b->depth - 1];
	E->entry_stage = 1;
	E->cur_field = vf;
	return BUILDER_OK;
}

SLOW static BuilderResult
field_name_slow(Builder *b, const char *bytes, size_t len, bool starting, bool done, bool escaped)
{
	Level *L;
	const ProtobufCMessageDescriptor *d;
	const ProtobufCFieldDescriptor *f;
	const char *name;
	size_t nlen;
	uint8_t *seen;
	bool in_map;

	SKIPPING(b, EV_NAME, done, builder_append_field_name(b->child, bytes, len, starting, done, escaped));
	if (b->depth == 0 || b->done)
		return fail(b, PROTOBUF_C_JSON_ERROR_SYNTAX, "a member name outside of an object");
	L = &b->levels[b->depth - 1];
	in_map = L->in_map;
	if ((L->cur_field != NULL && !in_map) || L->in_array)
		return fail(b, PROTOBUF_C_JSON_ERROR_SYNTAX, "a member name where a value is expected");

	if (starting && done) {			/* whole: no copy */
		name = bytes;
		nlen = len;
	} else {
		Move mv;
		uint8_t *p;

		if (starting)
			b->tmp.cur_size = 0;
		p = pad_alloc(b, &b->tmp, len, &mv);
		if (p == NULL)
			return nomem(b);
		memcpy(p, bytes, len);
		if (!done)
			return BUILDER_OK;
		name = (const char *) b->tmp.data;
		nlen = b->tmp.cur_size;
	}
	if (in_map) {
		BuilderResult r = map_key(b, name, nlen, escaped);

		b->tmp.cur_size = 0;
		return r;
	}

	if (escaped) {		/* escapes, in a name: rare */
		size_t m;

		if (name != (const char *) b->tmp.data) {	/* (not in the pad yet) */
			Move mv;
			uint8_t *p;

			b->tmp.cur_size = 0;
			p = pad_alloc(b, &b->tmp, nlen, &mv);
			if (p == NULL)
				return nomem(b);
			memcpy(p, name, nlen);
			name = (const char *) b->tmp.data;
		}
		m = unescape((char *) b->tmp.data, nlen);
		if (m >= (size_t) -2) {
			b->tmp.cur_size = 0;
			return fail(b, PROTOBUF_C_JSON_ERROR_SYNTAX, "bad escape in a member name");
		}
		nlen = m;
	}

	d = L->cur_message->descriptor;
	if (L->implicit == IMPL_ANY) {		/* the first member must be "@type" */
		const ProtobufCFieldDescriptor *uf = json_wkt_field(d, 1, PROTOBUF_C_TYPE_STRING);
		bool ok = nlen == 5 && memcmp(name, "@type", 5) == 0;

		b->tmp.cur_size = 0;
		if (!ok)
			return fail(b, PROTOBUF_C_JSON_ERROR_TYPE,
				    "an Any needs \"@type\" as its first member");
		L->seen[uf - d->fields] = 2;
		L->cur_field = uf;
		return BUILDER_OK;
	}
	f = find_field(d, name, nlen);
	if (f != NULL)
		L->next_field = (unsigned) (f - d->fields) + 1;
	if (f == NULL && b->is_any_child && nlen == 5 && memcmp(name, "@type", 5) == 0) {
		b->tmp.cur_size = 0;
		return fail(b, PROTOBUF_C_JSON_ERROR_DUPLICATE, "\"@type\" is given twice");
	}
	if (f == NULL) {
		char shown[56];

		if (b->flags & PROTOBUF_C_JSON_PARSER_IGNORE_UNKNOWN_FIELDS) {
			b->tmp.cur_size = 0;
			b->skip_on = b->special = true;	/* the value that follows is skipped */
			b->skip_depth = 0;
			return BUILDER_OK;
		}
		fail(b, PROTOBUF_C_JSON_ERROR_UNKNOWN_FIELD, "unknown field \"%s\" in %s",
		     printable(name, nlen, shown, sizeof shown), d->name);
		b->tmp.cur_size = 0;
		return BUILDER_ERROR;
	}
	b->tmp.cur_size = 0;
	seen = L->seen + (f - d->fields);
	if (*seen != 0)
		return fail(b, PROTOBUF_C_JSON_ERROR_DUPLICATE, "field %s is given twice", f->name);
	*seen = 2;
	L->cur_field = f;
	return BUILDER_OK;
}

BuilderResult
builder_append_field_name(Builder *b, const char *bytes, size_t len, bool starting, bool done,
			 bool escaped)
{
	SKIPPING(b, EV_NAME, done, builder_append_field_name(b->child, bytes, len, starting, done, escaped));
	if (starting && done && b->depth > 0 && !b->done) {
		/* The usual case: the whole name, of the field after the last one. */
		Level *L = &b->levels[b->depth - 1];

		if (L->cur_field == NULL && !L->in_array && !L->in_map && L->implicit != IMPL_ANY) {
			const ProtobufCMessageDescriptor *d = L->cur_message->descriptor;

			unsigned idx = L->next_field;
			bool hit = idx < d->n_fields && field_matches(d->fields + idx, bytes, len);

			if (!hit && !escaped) {		/* not the one expected: look it up */
				const ProtobufCFieldDescriptor *f = find_field(d, bytes, len);

				if (f != NULL) {
					idx = (unsigned) (f - d->fields);
					hit = true;
				}
			}
			if (hit && L->seen[idx] == 0) {
				L->seen[idx] = 2;
				L->cur_field = d->fields + idx;
				L->next_field = idx + 1;
				return BUILDER_OK;
			}
			/* unknown, a duplicate, or escaped: the slow case says which */
		}
	}
	return field_name_slow(b, bytes, len, starting, done, escaped);
}

BuilderResult
builder_append_string(Builder *b, const char *bytes, size_t len, bool starting, bool done,
		      unsigned sflags)
{
	SKIPPING(b, EV_PIECE, done, builder_append_string(b->child, bytes, len, starting, done, sflags));
	if (starting && done && b->depth > 0 && !b->done) {
		/* The usual case: a whole string, with no escape, for a string field. */
		unsigned k = b->depth - 1;
		Level *L = &b->levels[k];
		const ProtobufCFieldDescriptor *f = L->cur_field;

		if (f != NULL && f->type == PROTOBUF_C_TYPE_STRING && is_repeated(f) == L->in_array &&
		    !is_bd(f) && L->implicit != IMPL_ANY && !(sflags & BSTR_ESCAPED)) {
			uint8_t *p = level_alloc(b, k, POOL_STR, len + 1);
			char *cs;

			if (p == NULL)
				return nomem(b);
			copy_small(p, bytes, len);
			p[len] = '\0';
			cs = (char *) p;
			if (field_checks_utf8(f) && !(sflags & BSTR_ASCII) && !protobuf_c_validate_utf8(len, cs))
				return fail(b, PROTOBUF_C_JSON_ERROR_UTF8, "field %s: invalid UTF-8", f->name);
			return store(b, &cs);
		}
	}
	return string_slow(b, bytes, len, starting, done, sflags);
}

/* ========================================================================
 * ========================================================================
 *
 *   PART 2: THE LEXER
 *
 *   From bytes to the pieces of JSON values; the public ProtobufCJsonParser.
 *   It uses Part 1 only through protobuf-c-json-builder.h.
 *
 * ========================================================================
 * ======================================================================== */

#define DEFAULT_MAX_VALUE	((size_t) 16 << 20)

typedef enum {
	ST_TOP,			/* between the values of the input */
	ST_OBJ_FIRST,		/* after '{': a name or '}' */
	ST_OBJ_KEY,		/* after ',' in an object: a name */
	ST_COLON,		/* after a name */
	ST_VALUE,		/* after ':': a value */
	ST_ARR_FIRST,		/* after '[': a value or ']' */
	ST_ARR_VALUE,		/* after ',' in an array: a value */
	ST_AFTER_VALUE,		/* after a value: ',' or the end of the container */
	ST_STRING,		/* inside "..." */
	ST_NUMBER,		/* inside a number */
	ST_LITERAL,		/* inside true, false or null */
	/* comments (SKIP_COMMENTS): where they were met is kept in `resume` */
	ST_C_SLASH,		/* after a '/': another '/' or a '*' */
	ST_C_LINE,		/* in a // comment, to the end of the line */
	ST_C_BLOCK,		/* in a block comment */
	ST_C_STAR		/* in a block comment, after a '*' */
} State;

/* the states inside a number (ST_NUMBER) */
typedef enum {
	NS_START,		/* the first byte */
	NS_MINUS,		/* after '-': a digit */
	NS_ZERO,		/* after a leading 0 */
	NS_INT,			/* digits of the integer part */
	NS_DOT,			/* after '.': a digit */
	NS_FRAC,		/* digits of the fraction */
	NS_E,			/* after e or E: a sign or a digit */
	NS_ESIGN,		/* after the sign of the exponent: a digit */
	NS_EXP			/* digits of the exponent */
} NumState;

struct ProtobufCJsonParser {
	ProtobufCJsonMessageFn on_message;
	void *user_data;
	unsigned flags;
	unsigned max_depth;
	size_t max_value;
	ProtobufCAllocator *alloc;
	bool secure;
	bool root_ok;			/* the type of the messages is a JSON object */

	Builder builder;
	ProtobufCJsonError error;

	State state;
	State resume;			/* the state that a comment was met in */
	/* string */
	bool str_key, str_started, str_escaped;
	bool str_nonascii;		/* a byte of 0x80 or more, so far (strings that are not names) */
	unsigned esc;			/* 0, 1 after a backslash, 10+n for n hex digits to come */
	/* number */
	uint8_t num_state;
	bool num_started;
	/* literal */
	const char *lit;		/* the rest of the word that is read */
	unsigned lit_kind;		/* 0 true, 1 false, 2 null */

	/* the containers that are open: a bit each, 1 for an object */
	uint8_t *stack;
	unsigned depth;

	/* where we are: the bytes before this call, the line, and where it begins */
	uint64_t consumed;
	uint64_t line, line_start;
	/* where the token began, and the value (the message) */
	uint64_t tok_off;		/* (a token has no line break in it: its line is the current one) */
	uint64_t v_off;
	size_t n_values;
};

/* Is a value (or part of one) open? A comment is in the state that it was met in. */
#define IN_VALUE(r) ((r)->state >= ST_C_SLASH ? (r)->resume != ST_TOP : (r)->state != ST_TOP)

/* ------------------------------------------------------------------ */
/* errors */

static int
set_error(ProtobufCJsonParser *r, ProtobufCJsonErrorCode code, uint64_t off,
	  uint64_t line, uint64_t line_start, const char *fmt, ...)
{
	va_list ap;

	r->error.code = code;
	r->error.offset = off;
	r->error.line = line;
	r->error.column = off - line_start + 1;
	va_start(ap, fmt);
	vsnprintf(r->error.message, sizeof r->error.message, fmt, ap);
	va_end(ap);
	return 0;
}

/* An error at the byte `p` of the buffer `d` that is being read. */
#define OFF(r, d, p) ((r)->consumed + (uint64_t) ((p) - (d)))

static int
error_at(ProtobufCJsonParser *r, ProtobufCJsonErrorCode code, uint64_t off, const char *msg)
{
	return set_error(r, code, off, r->line, r->line_start, "%s", msg);
}

/* An error in the token that began at tok_off. */
static int
token_error(ProtobufCJsonParser *r, ProtobufCJsonErrorCode code, const char *msg)
{
	return set_error(r, code, r->tok_off, r->line, r->line_start, "%s", msg);
}

/* The builder failed: its message, at the token. */
static int
builder_failed(ProtobufCJsonParser *r)
{
	const ProtobufCJsonError *e = builder_error(&r->builder);

	r->error.code = e->code;
	r->error.offset = r->tok_off;
	r->error.line = r->line;
	r->error.column = r->tok_off - r->line_start + 1;
	memcpy(r->error.message, e->message, sizeof r->error.message);
	return 0;
}

#define BUILD(r, call) do { if ((call) != BUILDER_OK) return builder_failed(r); } while (0)

static void
token_start(ProtobufCJsonParser *r, uint64_t off)
{
	r->tok_off = off;
}

/* ------------------------------------------------------------------ */
/* the lexer */

/* Bytes that end a run inside a string: the quote, the backslash, and the
 * control characters, which JSON does not allow. */
static const unsigned char string_special[256] = {
	1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
	1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
	0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0,
};

/*
 * The first byte at or after p that ends a run in a string (see string_special),
 * or end. 8 bytes at a time: each of the three tests (quote, backslash, below
 * 0x20) flags the bytes that have it, and the first flag, which is exact, is
 * the byte.
 */
static inline const char *
scan_plain(const char *p, const char *end, uint64_t *high)
{
	uint64_t acc = 0;

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
	while (end - p >= 8) {
		uint64_t v, m;

		memcpy(&v, p, 8);
#define SWAR_ZERO(x) ((((x) - UINT64_C(0x0101010101010101)) & ~(x)) & UINT64_C(0x8080808080808080))
		m = SWAR_ZERO(v ^ UINT64_C(0x2222222222222222)) |
		    SWAR_ZERO(v ^ UINT64_C(0x5C5C5C5C5C5C5C5C)) |
		    ((v - UINT64_C(0x2020202020202020)) & ~v & UINT64_C(0x8080808080808080));
#undef SWAR_ZERO
		if (m != 0) {
			unsigned k = (unsigned) __builtin_ctzll(m) >> 3;

			if (high != NULL && k > 0)		/* the bytes before the flagged one */
				acc |= v & (~UINT64_C(0) >> (64 - 8 * k));
			if (high != NULL)
				*high |= acc;
			return p + k;
		}
		acc |= v;
		p += 8;
	}
#endif
	while (p < end && !string_special[(unsigned char) *p]) {
		acc |= (unsigned char) *p;
		p++;
	}
	if (high != NULL)
		*high |= acc;
	return p;
}

/* Does what scan_plain() looked at (its `high`) hold a byte of 0x80 or more? */
#define NON_ASCII(high) (((high) & UINT64_C(0x8080808080808080)) != 0)

static bool
is_hex(char c)
{
	return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static bool
top_is_object(const ProtobufCJsonParser *r)
{
	return (r->stack[(r->depth - 1) / 8] >> ((r->depth - 1) % 8)) & 1;
}

#define IS_DIGIT(ch) ((unsigned) ((ch) - '0') < 10)

/*
 * The run of digits that begins at q (the first is known to be a digit),
 * added to *w as decimal digits (*w * 10^n + the digits: it wraps if there are
 * too many, and the caller counts them). Returns the byte after the run.
 * The first few are taken one by one, which is quickest for the short numbers
 * that are the usual; a longer run goes 8 bytes at a time: 8 bytes are tested
 * for digits at once, and 8 digits become a number with three multiplications,
 * which do not wait for each other as `w * 10 + d` does.
 */
static inline const char *
scan_digits(const char *q, const char *end, uint64_t *wp)
{
	uint64_t w = *wp;

	w = w * 10 + (uint64_t) (*q++ - '0');
	if (q < end && IS_DIGIT(*q)) {
		w = w * 10 + (uint64_t) (*q++ - '0');
		if (q < end && IS_DIGIT(*q)) {
			w = w * 10 + (uint64_t) (*q++ - '0');
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
			while (end - q >= 8) {
				static const uint64_t pow10[8] = {
					1, 10, 100, 1000, 10000, 100000, 1000000, 10000000
				};
				uint64_t v, x, nd;
				unsigned k;

				memcpy(&v, q, 8);
				x = v ^ UINT64_C(0x3030303030303030);	/* a digit is 0..9 in its byte */
				/* the first byte that is not a digit has a high bit (the lower
				 * ones cannot carry into it) */
				nd = ((x + UINT64_C(0x7676767676767676)) | x) & UINT64_C(0x8080808080808080);
				if (nd == 0) {
					x = (x * 2561) >> 8;
					x = ((x & UINT64_C(0x00FF00FF00FF00FF)) * 6553601) >> 16;
					x = ((x & UINT64_C(0x0000FFFF0000FFFF)) * UINT64_C(42949672960001)) >> 32;
					w = w * 100000000 + x;
					q += 8;
					continue;
				}
				k = (unsigned) __builtin_ctzll(nd) >> 3;	/* digits before it */
				if (k > 0) {
					x <<= 64 - 8 * k;	/* zeros first: leading zeros */
					x = (x * 2561) >> 8;
					x = ((x & UINT64_C(0x00FF00FF00FF00FF)) * 6553601) >> 16;
					x = ((x & UINT64_C(0x0000FFFF0000FFFF)) * UINT64_C(42949672960001)) >> 32;
					w = w * pow10[k] + x;
					q += k;
				}
				*wp = w;
				return q;
			}
#endif
			while (q < end && IS_DIGIT(*q))
				w = w * 10 + (uint64_t) (*q++ - '0');
		}
	}
	*wp = w;
	return q;
}

/*
 * A number that is whole in the buffer: found with plain branches, which is
 * quicker than the state machine below (that is for a number that is cut by
 * the end of the buffer, and goes on in the next call). Returns 1 with *qp at
 * the byte after the number, 0 if the buffer ends before the number is known
 * to be over, or -1 with *qp at the byte that is wrong.
 */
static inline int
scan_number(const char *p, const char *end, const char **qp, BuilderNumber *n)
{
	const char *q = p, *s;
	uint64_t w = 0;
	unsigned digits = 0;
	int e10 = 0;

	/* the digits are summed as they go by, for the builder (a number with more than 19
	 * digits is not `usable`: w has wrapped, and the builder reads the text) */
	n->neg = 0;
	n->is_integer = 1;
	if (q < end && *q == '-') {
		n->neg = 1;
		q++;
	}
	if (q >= end)
		return 0;
	if (*q == '0') {
		q++;
	} else if (IS_DIGIT(*q)) {
		s = q;
		q = scan_digits(q, end, &w);
		digits = (unsigned) (q - s);
	} else {
		*qp = q;
		return -1;
	}
	if (q >= end)
		return 0;
	if (*q == '.') {
		q++;
		if (q >= end)
			return 0;
		if (!IS_DIGIT(*q)) {
			*qp = q;
			return -1;
		}
		s = q;
		q = scan_digits(q, end, &w);
		if (q >= end)
			return 0;
		digits += (unsigned) (q - s);
		e10 = -(int) (q - s);
		n->is_integer = 0;
	}
	if (*q == 'e' || *q == 'E') {
		bool eneg = false;
		long ex = 0;

		q++;
		if (q >= end)
			return 0;
		if (*q == '+' || *q == '-') {
			eneg = *q == '-';
			q++;
			if (q >= end)
				return 0;
		}
		if (!IS_DIGIT(*q)) {
			*qp = q;
			return -1;
		}
		do {
			if (ex < 100000)
				ex = ex * 10 + (*q - '0');
			q++;
		} while (q < end && IS_DIGIT(*q));
		if (q >= end)
			return 0;
		e10 += (int) (eneg ? -ex : ex);
		n->is_integer = 0;
	}
	n->w = w;
	n->e10 = e10;
	n->usable = digits <= 19;
	*qp = q;
	return 1;
}

/* A container is opened: the nesting, and the check of it. */
static int
push_container(ProtobufCJsonParser *r, bool is_object)
{
	if (r->depth >= r->max_depth)
		return token_error(r, PROTOBUF_C_JSON_ERROR_TOO_DEEP, "nested too deeply");
	if (r->tok_off - r->v_off > r->max_value)
		return token_error(r, PROTOBUF_C_JSON_ERROR_TOO_LARGE, "value too long");
	if (is_object)
		r->stack[r->depth / 8] |= (uint8_t) (1 << (r->depth % 8));
	else
		r->stack[r->depth / 8] &= (uint8_t) ~(1 << (r->depth % 8));
	r->depth++;
	return 1;
}

/* The top level message is complete: hand it out. */
static int
emit(ProtobufCJsonParser *r)
{
	int ok;

	r->n_values++;
	ok = r->on_message(builder_root(&r->builder), r->user_data);
	builder_reset(&r->builder);
	if (!ok)
		return token_error(r, PROTOBUF_C_JSON_ERROR_ABORTED, "stopped by the callback");
	return 1;
}

/* The state after a value: for the top level, the next message. */
static void
after_value(ProtobufCJsonParser *r)
{
	r->state = r->depth == 0 ? ST_TOP : ST_AFTER_VALUE;
}

/* The start of a value, at *p (not white space). Returns 0 on error, 2 for the
 * start of a comment (when they are skipped), else 1. */
static int
value_start(ProtobufCJsonParser *r, const char *d, const char **pp, const char *end)
{
	const char *p = *pp;
	char c = *p;

	token_start(r, OFF(r, d, p));
	switch (c) {
	case '{':
		if (!push_container(r, true))
			return 0;
		BUILD(r, builder_begin_object(&r->builder));
		r->state = ST_OBJ_FIRST;
		p++;
		break;
	case '[':
		if (!push_container(r, false))
			return 0;
		BUILD(r, builder_begin_array(&r->builder));
		r->state = ST_ARR_FIRST;
		p++;
		break;
	case '"':
		r->state = ST_STRING;
		r->str_key = false;
		r->str_started = r->str_escaped = r->str_nonascii = false;
		r->esc = 0;
		p++;
		break;
	case '-': case '0': case '1': case '2': case '3': case '4':
	case '5': case '6': case '7': case '8': case '9': {
		const char *q;
		BuilderNumber num;
		int rc = scan_number(p, end, &q, &num);

		if (rc < 0)
			return error_at(r, PROTOBUF_C_JSON_ERROR_SYNTAX, OFF(r, d, q), "a digit is expected");
		if (rc > 0) {		/* all here: parsed where it is, without a copy */
			BUILD(r, builder_append_number_scanned(&r->builder, p, (size_t) (q - p), &num));
			after_value(r);
			p = q;
			/* the usual next thing in an array of numbers: ',' */
			if (p < end && *p == ',' && !top_is_object(r)) {
				p++;
				r->state = ST_ARR_VALUE;
			}
			break;
		}
		r->state = ST_NUMBER;	/* cut by the end of the buffer: the byte is part of it */
		r->num_state = NS_START;
		r->num_started = false;
		break;
	}
	case '+':			/* not JSON: for the builder to say what is wrong */
		BUILD(r, builder_append_number(&r->builder, p, 1, true, true));
		return token_error(r, PROTOBUF_C_JSON_ERROR_SYNTAX, "not a JSON value");
	case 't':
		if (end - p >= 4 && memcmp(p, "true", 4) == 0) {	/* all here */
			BUILD(r, builder_set_bool(&r->builder, true));
			after_value(r);
			p += 4;
			break;
		}
		r->state = ST_LITERAL;
		r->lit = "rue";
		r->lit_kind = 0;
		p++;
		break;
	case 'f':
		if (end - p >= 5 && memcmp(p, "false", 5) == 0) {	/* all here */
			BUILD(r, builder_set_bool(&r->builder, false));
			after_value(r);
			p += 5;
			break;
		}
		r->state = ST_LITERAL;
		r->lit = "alse";
		r->lit_kind = 1;
		p++;
		break;
	case 'n':
		if (end - p >= 4 && memcmp(p, "null", 4) == 0) {	/* all here */
			BUILD(r, builder_set_null(&r->builder));
			after_value(r);
			p += 4;
			break;
		}
		r->state = ST_LITERAL;
		r->lit = "ull";
		r->lit_kind = 2;
		p++;
		break;
	default:
		if (c == '/' && (r->flags & PROTOBUF_C_JSON_PARSER_SKIP_COMMENTS))
			return 2;		/* a comment: the caller skips it */
		return token_error(r, PROTOBUF_C_JSON_ERROR_SYNTAX, "a value is expected");
	}
	(void) end;
	*pp = p;
	return 1;
}

/* A '}' or ']' at p: the end of the container. */
static int
close_container(ProtobufCJsonParser *r, const char *d, const char *p)
{
	bool obj = *p == '}';

	token_start(r, OFF(r, d, p));
	if (r->depth == 0 || top_is_object(r) != obj)
		return token_error(r, PROTOBUF_C_JSON_ERROR_SYNTAX,
				   obj ? "mismatched '}'" : "mismatched ']'");
	r->depth--;
	if (obj)
		BUILD(r, builder_end_object(&r->builder));
	else
		BUILD(r, builder_end_array(&r->builder));
	if (r->depth == 0) {
		/* the value is complete: but not if it was too long */
		if (OFF(r, d, p) + 1 - r->v_off > r->max_value)
			return token_error(r, PROTOBUF_C_JSON_ERROR_TOO_LARGE, "value too long");
		r->state = ST_TOP;
		return emit(r);
	}
	r->state = ST_AFTER_VALUE;
	return 1;
}

/* After a state change: if the next byte is there and is not white space (or a
 * control character, which is an error), go straight to the code of the
 * state, which then has c; otherwise fall back to the loop, which deals with
 * white space and the end of the buffer. */
#define NEXT(label) do { if (p < end && (unsigned char) *p > ' ') { \
	c = (unsigned char) *p; goto label; } } while (0)
/* A '/' where a token is expected: a comment, if they are skipped. (Only in
 * the places that would otherwise fail, so the usual path has no check.) */
#define COMMENT_IF_SLASH() do { if (c == '/' && (r->flags & PROTOBUF_C_JSON_PARSER_SKIP_COMMENTS)) \
	goto start_comment; } while (0)
#define NEXT_IF_AFTER_VALUE() do { if (r->state == ST_AFTER_VALUE) NEXT(state_after_value); } while (0)

protobuf_c_boolean
protobuf_c_json_parser_feed(ProtobufCJsonParser *r, const void *data, size_t len)
{
	const char *d = data, *p = d, *end = d + len;

	if (r->error.code != PROTOBUF_C_JSON_ERROR_NONE)
		return 0;
	if (r->on_message == NULL)
		return error_at(r, PROTOBUF_C_JSON_ERROR_UNSUPPORTED, r->consumed,
				"the parser has no on_message: use feed_document()");
	while (p < end) {
		unsigned char c;

		switch (r->state) {

		case ST_STRING: {
			const char *s = p;
			bool closed = false;
			uint64_t high = 0;

			while (p < end) {
				if (r->esc == 0) {
					p = scan_plain(p, end, &high);
					if (p >= end)
						break;
					if (*p == '"') {
						closed = true;
						break;
					}
					if (*p == '\\') {
						r->esc = 1;
						r->str_escaped = true;
						p++;
						continue;
					}
					return error_at(r, PROTOBUF_C_JSON_ERROR_SYNTAX, OFF(r, d, p),
							"a control character in a string");
				}
				c = (unsigned char) *p;
				if (r->esc == 1) {
					if (c == 'u')
						r->esc = 14;
					else if (c == '"' || c == '\\' || c == '/' || c == 'b' ||
						 c == 'f' || c == 'n' || c == 'r' || c == 't')
						r->esc = 0;
					else
						return error_at(r, PROTOBUF_C_JSON_ERROR_SYNTAX, OFF(r, d, p),
								"bad escape in a string");
				} else {
					if (!is_hex((char) c))
						return error_at(r, PROTOBUF_C_JSON_ERROR_SYNTAX, OFF(r, d, p),
								"bad \\u escape in a string");
					if (--r->esc == 10)
						r->esc = 0;
				}
				p++;
			}
			/* the bytes from s to p, in the string (all but the quote) */
			if (NON_ASCII(high))
				r->str_nonascii = true;
			if (r->str_key)
				BUILD(r, builder_append_field_name(&r->builder, s, (size_t) (p - s),
								   !r->str_started, closed, r->str_escaped));
			else
				BUILD(r, builder_append_string(&r->builder, s, (size_t) (p - s),
							       !r->str_started, closed,
							       (r->str_escaped ? BSTR_ESCAPED : 0) |
							       (r->str_nonascii ? 0 : BSTR_ASCII)));
			r->str_started = true;
			if (OFF(r, d, p) - r->v_off > r->max_value) {
				token_start(r, OFF(r, d, p));
				return token_error(r, PROTOBUF_C_JSON_ERROR_TOO_LARGE, "value too long");
			}
			if (closed) {
				p++;		/* the quote */
				if (r->str_key) {
					r->state = ST_COLON;
					NEXT(state_colon);
				} else {
					after_value(r);
					NEXT_IF_AFTER_VALUE();
				}
			}
			continue;
		}

		case ST_NUMBER: {
			const char *s = p;
			unsigned ns = r->num_state;
			bool ended = false;

#define NUM_ERR(msg) do { r->num_state = (uint8_t) ns; \
	return error_at(r, PROTOBUF_C_JSON_ERROR_SYNTAX, OFF(r, d, p), (msg)); } while (0)
#define NS_GO(state, label) do { ns = (state); if (++p < end) goto label; goto num_out; } while (0)
#define NS_DIGITS() do { p++; } while (p < end && IS_DIGIT(*p))
			/* one label per state: a state goes straight to the next */
			switch (ns) {
			case NS_START: goto ns_start;
			case NS_MINUS: goto ns_minus;
			case NS_INT: goto ns_int;
			case NS_ZERO: goto ns_zero;
			case NS_DOT: goto ns_dot;
			case NS_FRAC: goto ns_frac;
			case NS_E: goto ns_e;
			case NS_ESIGN: goto ns_esign;
			default: goto ns_exp;
			}
		ns_start:
			c = (unsigned char) *p;
			if (c == '-')
				NS_GO(NS_MINUS, ns_minus);
			if (c == '0')
				NS_GO(NS_ZERO, ns_zero);
			NS_GO(NS_INT, ns_int);
		ns_minus:
			c = (unsigned char) *p;
			if (c == '0')
				NS_GO(NS_ZERO, ns_zero);
			if (c >= '1' && c <= '9')
				NS_GO(NS_INT, ns_int);
			NUM_ERR("a digit is expected");
		ns_int:
			c = (unsigned char) *p;
			if (IS_DIGIT(c)) {
				NS_DIGITS();
				ns = NS_INT;
				if (p >= end)
					goto num_out;
				c = (unsigned char) *p;
			}
			goto ns_after_int;
		ns_zero:
			c = (unsigned char) *p;
		ns_after_int:
			if (c == '.')
				NS_GO(NS_DOT, ns_dot);
			if (c == 'e' || c == 'E')
				NS_GO(NS_E, ns_e);
			ended = true;
			goto num_out;
		ns_dot:
			c = (unsigned char) *p;
			if (!IS_DIGIT(c))
				NUM_ERR("a digit is expected after the point");
			NS_GO(NS_FRAC, ns_frac);
		ns_frac:
			c = (unsigned char) *p;
			if (IS_DIGIT(c)) {
				NS_DIGITS();
				ns = NS_FRAC;
				if (p >= end)
					goto num_out;
				c = (unsigned char) *p;
			}
			if (c == 'e' || c == 'E')
				NS_GO(NS_E, ns_e);
			ended = true;
			goto num_out;
		ns_e:
			c = (unsigned char) *p;
			if (c == '+' || c == '-')
				NS_GO(NS_ESIGN, ns_esign);
			if (IS_DIGIT(c))
				NS_GO(NS_EXP, ns_exp);
			NUM_ERR("a digit is expected in the exponent");
		ns_esign:
			c = (unsigned char) *p;
			if (!IS_DIGIT(c))
				NUM_ERR("a digit is expected in the exponent");
			NS_GO(NS_EXP, ns_exp);
		ns_exp:
			c = (unsigned char) *p;
			if (IS_DIGIT(c)) {
				NS_DIGITS();
				ns = NS_EXP;
				if (p >= end)
					goto num_out;
			}
			ended = true;
		num_out:
			r->num_state = (uint8_t) ns;
			BUILD(r, builder_append_number(&r->builder, s, (size_t) (p - s),
						       !r->num_started, ended));
			r->num_started = true;
			if (ended) {
				after_value(r);
				/* the usual next thing in an array of numbers: ',' and another */
				if (p < end && *p == ',' && !top_is_object(r)) {
					p++;
					r->state = ST_ARR_VALUE;
					if (p < end && (IS_DIGIT(*p) || *p == '-')) {
						token_start(r, OFF(r, d, p));
						r->state = ST_NUMBER;
						r->num_state = NS_START;
						r->num_started = false;
					}
				} else {
					NEXT_IF_AFTER_VALUE();
				}
			}
			continue;
		}

		case ST_LITERAL: {
			while (p < end && *r->lit != '\0') {
				if (*p != *r->lit)
					return error_at(r, PROTOBUF_C_JSON_ERROR_SYNTAX, OFF(r, d, p),
							"bad literal");
				p++;
				r->lit++;
			}
			if (*r->lit != '\0')
				continue;	/* more to come */
			if (r->lit_kind == 2)
				BUILD(r, builder_set_null(&r->builder));
			else
				BUILD(r, builder_set_bool(&r->builder, r->lit_kind == 0));
			after_value(r);
			NEXT_IF_AFTER_VALUE();
			continue;
		}

		case ST_C_SLASH:
			if (*p == '/')
				r->state = ST_C_LINE;
			else if (*p == '*')
				r->state = ST_C_BLOCK;
			else
				return error_at(r, PROTOBUF_C_JSON_ERROR_SYNTAX, OFF(r, d, p),
						"'/' must begin a comment");
			p++;
			continue;

		case ST_C_LINE: {	/* up to the line break, which is white space again */
			const char *nl = memchr(p, '\n', (size_t) (end - p));

			if (nl == NULL) {
				p = end;
			} else {
				p = nl;
				r->state = r->resume;
			}
			continue;
		}

		case ST_C_BLOCK:
			while (p < end) {
				c = (unsigned char) *p++;
				if (c == '*') {
					r->state = ST_C_STAR;
					break;
				}
				if (c == '\n') {
					r->line++;
					r->line_start = OFF(r, d, p);
				}
			}
			continue;

		case ST_C_STAR:
			if (*p == '/') {
				r->state = r->resume;
				p++;
			} else if (*p == '*') {
				p++;
			} else {
				r->state = ST_C_BLOCK;	/* (the byte is looked at again: it may be a line break) */
			}
			continue;

		default:
			break;
		}

		/* between tokens */
		c = (unsigned char) *p;
		if (c == ' ' || c == '\t' || c == '\r') {
			p++;
			continue;
		}
		if (c == '\n') {
			r->line++;
			r->line_start = OFF(r, d, p) + 1;
			p++;
			continue;
		}
		switch (r->state) {
		case ST_TOP:
			COMMENT_IF_SLASH();
			token_start(r, OFF(r, d, p));
			if ((r->flags & PROTOBUF_C_JSON_PARSER_SINGLE_VALUE) && r->n_values > 0)
				return token_error(r, PROTOBUF_C_JSON_ERROR_TRAILING, "data after the value");
			if (c != '{')
				return token_error(r, PROTOBUF_C_JSON_ERROR_SYNTAX, "a JSON object is expected");
			if (!r->root_ok)
				return token_error(r, PROTOBUF_C_JSON_ERROR_UNSUPPORTED,
						   "the type of the messages is not a JSON object and cannot be a top level message");
			r->v_off = OFF(r, d, p);
			if (!push_container(r, true))
				return 0;
			BUILD(r, builder_begin_object(&r->builder));
			r->state = ST_OBJ_FIRST;
			p++;
			NEXT(state_obj_first);
			break;

		case ST_OBJ_FIRST:
		state_obj_first:
			if (c == '}') {
				if (!close_container(r, d, p))
					return 0;
				p++;
				NEXT_IF_AFTER_VALUE();
				break;
			}
			/* fall through */
		case ST_OBJ_KEY:
		state_obj_key:
			if (c != '"') {
				COMMENT_IF_SLASH();
				return (token_start(r, OFF(r, d, p)),
					token_error(r, PROTOBUF_C_JSON_ERROR_SYNTAX, "a member name is expected"));
			}
			token_start(r, OFF(r, d, p));
			{	/* the usual name: all here, with no escape: no state to keep */
				const char *q = p + 1;

				q = scan_plain(q, end, NULL);
				if (q < end && *q == '"') {
					BUILD(r, builder_append_field_name(&r->builder, p + 1, (size_t) (q - p - 1),
									   true, true, false));
					if (OFF(r, d, q) - r->v_off > r->max_value) {
						token_start(r, OFF(r, d, q));
						return token_error(r, PROTOBUF_C_JSON_ERROR_TOO_LARGE,
								   "value too long");
					}
					p = q + 1;
					r->state = ST_COLON;
					NEXT(state_colon);
					break;
				}
			}
			r->state = ST_STRING;
			r->str_key = true;
			r->str_started = r->str_escaped = r->str_nonascii = false;
			r->esc = 0;
			p++;
			break;

		case ST_COLON:
		state_colon:
			if (c != ':') {
				COMMENT_IF_SLASH();
				return (token_start(r, OFF(r, d, p)),
					token_error(r, PROTOBUF_C_JSON_ERROR_SYNTAX, "':' expected"));
			}
			r->state = ST_VALUE;
			p++;
			NEXT(state_value);
			break;

		case ST_ARR_FIRST:
		state_arr_first:
			if (c == ']') {
				if (!close_container(r, d, p))
					return 0;
				p++;
				NEXT_IF_AFTER_VALUE();
				break;
			}
			/* fall through */
		case ST_VALUE:
		case ST_ARR_VALUE:
		state_value:
			{
				int rc = value_start(r, d, &p, end);

				if (rc != 1) {
					if (rc == 2)
						goto start_comment;
					return 0;
				}
			}
			if (r->state == ST_AFTER_VALUE)
				NEXT(state_after_value);
			else if (r->state == ST_OBJ_FIRST)
				NEXT(state_obj_first);
			else if (r->state == ST_ARR_FIRST)
				NEXT(state_arr_first);
			else if (r->state == ST_ARR_VALUE)
				NEXT(state_value);
			break;

		case ST_AFTER_VALUE:
		state_after_value:
			if (c == ',') {
				p++;
				if (top_is_object(r)) {
					r->state = ST_OBJ_KEY;
					NEXT(state_obj_key);
				} else {
					r->state = ST_ARR_VALUE;
					NEXT(state_value);
				}
			} else if (c == '}' || c == ']') {
				if (!close_container(r, d, p))
					return 0;
				p++;
				NEXT_IF_AFTER_VALUE();
			} else {
				COMMENT_IF_SLASH();
				return (token_start(r, OFF(r, d, p)),
					token_error(r, PROTOBUF_C_JSON_ERROR_SYNTAX,
						    top_is_object(r) ? "',' or '}' expected" :
								       "',' or ']' expected"));
			}
			break;

		default:
			break;
		}
		continue;

	start_comment:		/* a '/' where a token was expected, and comments are skipped */
		r->resume = r->state;
		r->state = ST_C_SLASH;
		p++;
	}
	r->consumed += len;
	if (IN_VALUE(r) && r->consumed - r->v_off > r->max_value) {
		token_start(r, r->consumed);
		return token_error(r, PROTOBUF_C_JSON_ERROR_TOO_LARGE, "value too long");
	}
	return 1;
}

/* ------------------------------------------------------------------ */
/* whole documents */

/*
 * One document in one buffer: a recursive descent over the bytes, which does
 * what the lexer does but with no state to keep between calls, so with no
 * pieces, no `starting` and `done`, and plain loops. Every name and string is
 * whole, and the builder is told so. The errors are the same as the
 * lexer's (and their line and column are found only when there is one).
 */

typedef struct {
	ProtobufCJsonParser *r;
	const char *d, *end;
	unsigned depth;
	bool comments;			/* SKIP_COMMENTS */
} Doc;

/* The line and column of the byte p are worked out, for an error. (These
 * return NULL: the pointer that the parsing functions return for failure.) */
static const char *
doc_error(Doc *D, ProtobufCJsonErrorCode code, const char *p, const char *msg)
{
	uint64_t line = 1, line_start = 0;
	const char *q;

	for (q = D->d; q < p; q++)
		if (*q == '\n') {
			line++;
			line_start = (uint64_t) (q - D->d) + 1;
		}
	set_error(D->r, code, (uint64_t) (p - D->d), line, line_start, "%s", msg);
	return NULL;
}

static const char *
doc_incomplete(Doc *D)
{
	return doc_error(D, PROTOBUF_C_JSON_ERROR_INCOMPLETE, D->end, "the input ends inside a value");
}

/* The builder said no to the token that began at `tok`. */
static const char *
doc_builder_failed(Doc *D, const char *tok)
{
	ProtobufCJsonParser *r = D->r;
	const ProtobufCJsonError *e = builder_error(&r->builder);
	uint64_t line = 1, line_start = 0;
	const char *q;

	for (q = D->d; q < tok; q++)
		if (*q == '\n') {
			line++;
			line_start = (uint64_t) (q - D->d) + 1;
		}
	r->error.code = e->code;
	r->error.offset = (uint64_t) (tok - D->d);
	r->error.line = line;
	r->error.column = r->error.offset - line_start + 1;
	memcpy(r->error.message, e->message, sizeof r->error.message);
	return NULL;
}

#define DBUILD(D, tok, call) do { if ((call) != BUILDER_OK) return doc_builder_failed((D), (tok)); } while (0)
static const char *doc_skip(Doc *D, const char *p);
/* Skip white space: takes a Doc *, and returns NULL from the function that
 * uses it on an error. DOC_WS leaves a comment alone (the places that find
 * what they do not expect look for one: DOC_SLASH, so the usual path has no
 * check); DOC_WSC skips comments too, where there are few of these. */
#define DOC_WS(D, p, end) do { \
	while ((p) < (end) && (unsigned char) *(p) <= ' ' && \
	       (*(p) == ' ' || *(p) == '\n' || *(p) == '\t' || *(p) == '\r')) (p)++; \
	} while (0)
#define DOC_WSC(D, p, end) do { \
	DOC_WS(D, p, end); \
	if ((p) < (end) && *(p) == '/' && (D)->comments) { \
		(p) = doc_skip((D), (p)); \
		if ((p) == NULL) return NULL; \
	} } while (0)
/* *p is not what is expected: if it is the start of a comment, skip it and go to `label`. */
#define DOC_SLASH(D, p, label) do { \
	if (*(p) == '/' && (D)->comments) { \
		(p) = doc_skip((D), (p)); \
		if ((p) == NULL) return NULL; \
		goto label; \
	} } while (0)

/* White space and comments at p; the place after them, or NULL on an error. */
static const char *
doc_skip(Doc *D, const char *p)
{
	const char *end = D->end, *q;

	for (;;) {
		while (p < end && (*p == ' ' || *p == '\n' || *p == '\t' || *p == '\r'))
			p++;
		if (p >= end || *p != '/')
			return p;
		if (p + 1 >= end)
			return doc_error(D, PROTOBUF_C_JSON_ERROR_INCOMPLETE, end,
					 "the input ends inside a comment");
		if (p[1] == '/') {
			q = memchr(p + 2, '\n', (size_t) (end - p - 2));
			if (q == NULL)
				return end;
			p = q;
		} else if (p[1] == '*') {
			for (q = p + 2;; q++) {
				q = memchr(q, '*', (size_t) (end - q));
				if (q == NULL || q + 1 >= end)
					return doc_error(D, PROTOBUF_C_JSON_ERROR_INCOMPLETE, end,
							 "the input ends inside a comment");
				if (q[1] == '/')
					break;
			}
			p = q + 2;
		} else {
			return doc_error(D, PROTOBUF_C_JSON_ERROR_SYNTAX, p + 1, "'/' must begin a comment");
		}
	}
}

/* Each takes the place where the thing begins and returns the place after it,
 * or NULL if there was an error (which is set). */
static const char *doc_value(Doc *D, const char *p);

/* The string (or name) at p, which is the opening quote. */
static const char *
doc_string(Doc *D, const char *tok, bool key)
{
	const char *p = tok + 1, *s = p, *end = D->end;
	bool escaped = false;
	uint64_t high = 0;

	for (;;) {
		p = scan_plain(p, end, key ? NULL : &high);
		if (p >= end)
			return doc_incomplete(D);
		if (*p == '"')
			break;
		if (*p != '\\')
			return doc_error(D, PROTOBUF_C_JSON_ERROR_SYNTAX, p,
					 "a control character in a string");
		escaped = true;
		if (++p >= end)
			return doc_incomplete(D);
		if (*p == 'u') {
			int i;

			for (i = 1; i <= 4; i++) {
				if (p + i >= end)
					return doc_incomplete(D);
				if (!is_hex(p[i]))
					return doc_error(D, PROTOBUF_C_JSON_ERROR_SYNTAX, p + i,
							 "bad \\u escape in a string");
			}
			p += 5;
		} else if (*p == '"' || *p == '\\' || *p == '/' || *p == 'b' || *p == 'f' ||
			   *p == 'n' || *p == 'r' || *p == 't') {
			p++;
		} else {
			return doc_error(D, PROTOBUF_C_JSON_ERROR_SYNTAX, p, "bad escape in a string");
		}
	}
	if (key)
		DBUILD(D, tok, builder_append_field_name(&D->r->builder, s, (size_t) (p - s), true, true, escaped));
	else
		DBUILD(D, tok, builder_append_string(&D->r->builder, s, (size_t) (p - s), true, true,
						      (escaped ? BSTR_ESCAPED : 0) | (NON_ASCII(high) ? 0 : BSTR_ASCII)));
	return p + 1;
}

/* The object at p, which is the '{'. */
static const char *
doc_object(Doc *D, const char *p)
{
	Builder *b = &D->r->builder;
	const char *end = D->end;

	if (D->depth >= D->r->max_depth)
		return doc_error(D, PROTOBUF_C_JSON_ERROR_TOO_DEEP, p, "nested too deeply");
	D->depth++;
	DBUILD(D, p, builder_begin_object(b));
	p++;
	DOC_WSC(D, p, end);
	if (p < end && *p == '}')
		goto close;
	for (;;) {
	name:
		DOC_WS(D, p, end);
		if (p >= end)
			return doc_incomplete(D);
		if (*p != '"') {
			DOC_SLASH(D, p, name);
			return doc_error(D, PROTOBUF_C_JSON_ERROR_SYNTAX, p, "a member name is expected");
		}
		p = doc_string(D, p, true);
		if (p == NULL)
			return NULL;
	colon:
		DOC_WS(D, p, end);
		if (p >= end)
			return doc_incomplete(D);
		if (*p != ':') {
			DOC_SLASH(D, p, colon);
			return doc_error(D, PROTOBUF_C_JSON_ERROR_SYNTAX, p, "':' expected");
		}
		p++;
		DOC_WS(D, p, end);
		if (p >= end)
			return doc_incomplete(D);
		p = doc_value(D, p);
		if (p == NULL)
			return NULL;
	after:
		DOC_WS(D, p, end);
		if (p >= end)
			return doc_incomplete(D);
		if (*p == ',') {
			p++;
			continue;
		}
		if (*p == '}')
			break;
		DOC_SLASH(D, p, after);
		return doc_error(D, PROTOBUF_C_JSON_ERROR_SYNTAX, p, "',' or '}' expected");
	}
close:
	DBUILD(D, p, builder_end_object(b));
	D->depth--;
	return p + 1;
}

/* The array at p, which is the '['. */
static const char *
doc_array(Doc *D, const char *p)
{
	Builder *b = &D->r->builder;
	const char *end = D->end;

	if (D->depth >= D->r->max_depth)
		return doc_error(D, PROTOBUF_C_JSON_ERROR_TOO_DEEP, p, "nested too deeply");
	D->depth++;
	DBUILD(D, p, builder_begin_array(b));
	p++;
	DOC_WSC(D, p, end);
	if (p < end && *p == ']')
		goto close;
	for (;;) {
		DOC_WS(D, p, end);
		if (p >= end)
			return doc_incomplete(D);
		p = doc_value(D, p);
		if (p == NULL)
			return NULL;
	after:
		DOC_WS(D, p, end);
		if (p >= end)
			return doc_incomplete(D);
		if (*p == ',') {
			p++;
			continue;
		}
		if (*p == ']')
			break;
		DOC_SLASH(D, p, after);
		return doc_error(D, PROTOBUF_C_JSON_ERROR_SYNTAX, p, "',' or ']' expected");
	}
close:
	DBUILD(D, p, builder_end_array(b));
	D->depth--;
	return p + 1;
}

/* A value, at p (not white space, and not the end). */
static const char *
doc_value(Doc *D, const char *p)
{
	Builder *b = &D->r->builder;
	const char *end = D->end;

	switch (*p) {
	case '{':
		return doc_object(D, p);
	case '[':
		return doc_array(D, p);
	case '"':
		return doc_string(D, p, false);
	case '-': case '0': case '1': case '2': case '3': case '4':
	case '5': case '6': case '7': case '8': case '9': {
		BuilderNumber num;
		const char *q;
		int rc = scan_number(p, end, &q, &num);

		if (rc < 0)
			return doc_error(D, PROTOBUF_C_JSON_ERROR_SYNTAX, q, "a digit is expected");
		if (rc == 0)
			return doc_incomplete(D);
		DBUILD(D, p, builder_append_number_scanned(b, p, (size_t) (q - p), &num));
		return q;
	}
	case 't':
		if (end - p < 4 || memcmp(p, "true", 4) != 0)
			goto bad_literal;
		DBUILD(D, p, builder_set_bool(b, true));
		return p + 4;
	case 'f':
		if (end - p < 5 || memcmp(p, "false", 5) != 0)
			goto bad_literal;
		DBUILD(D, p, builder_set_bool(b, false));
		return p + 5;
	case 'n':
		if (end - p < 4 || memcmp(p, "null", 4) != 0)
			goto bad_literal;
		DBUILD(D, p, builder_set_null(b));
		return p + 4;
	default:
		if (*p == '/' && D->comments) {		/* a comment before the value */
			p = doc_skip(D, p);
			if (p == NULL)
				return NULL;
			if (p >= end)
				return doc_incomplete(D);
			return doc_value(D, p);
		}
		return doc_error(D, PROTOBUF_C_JSON_ERROR_SYNTAX, p, "a value is expected");
	}
bad_literal:
	{	/* where it goes wrong, or the end if the input stops in it */
		const char *word = *p == 't' ? "true" : *p == 'f' ? "false" : "null";
		const char *q = p;

		while (q < end && *word != '\0' && *q == *word) {
			q++;
			word++;
		}
		if (q >= end)
			return doc_incomplete(D);
		return doc_error(D, PROTOBUF_C_JSON_ERROR_SYNTAX, q, "bad literal");
	}
}

const ProtobufCMessage *
protobuf_c_json_parser_feed_document(ProtobufCJsonParser *r, const char *data, size_t len,
				     const char **end_out)
{
	Doc D;
	const char *p = data, *end = data + len;

	if (r->error.code != PROTOBUF_C_JSON_ERROR_NONE)
		return NULL;
	D.r = r;
	D.d = data;
	D.end = end;
	D.depth = 0;
	D.comments = (r->flags & PROTOBUF_C_JSON_PARSER_SKIP_COMMENTS) != 0;
	if (r->state != ST_TOP || r->depth != 0) {
		doc_error(&D, PROTOBUF_C_JSON_ERROR_UNSUPPORTED, data,
			  "feed_document() while a value from feed() is not complete");
		return NULL;
	}
	builder_reset(&r->builder);		/* the message of the last call is gone */
	DOC_WSC(&D, p, end);
	if (p >= end) {
		if (end_out != NULL) {		/* nothing more: not an error */
			*end_out = end;
			return NULL;
		}
		doc_error(&D, PROTOBUF_C_JSON_ERROR_INCOMPLETE, end, "the input holds no value");
		return NULL;
	}
	if (*p != '{') {
		doc_error(&D, PROTOBUF_C_JSON_ERROR_SYNTAX, p, "a JSON object is expected");
		return NULL;
	}
	if (!r->root_ok) {
		doc_error(&D, PROTOBUF_C_JSON_ERROR_UNSUPPORTED, p,
			  "the type of the messages is not a JSON object and cannot be a top level message");
		return NULL;
	}
	{
		const char *start = p;

		p = doc_object(&D, p);
		if (p == NULL)
			return NULL;
		if ((uint64_t) (p - start) > r->max_value) {
			doc_error(&D, PROTOBUF_C_JSON_ERROR_TOO_LARGE, start, "value too long");
			return NULL;
		}
	}
	if (end_out != NULL) {
		*end_out = p;
	} else {
		DOC_WSC(&D, p, end);
		if (p < end) {
			doc_error(&D, PROTOBUF_C_JSON_ERROR_TRAILING, p, "data after the value");
			return NULL;
		}
	}
	r->n_values++;
	return builder_root(&r->builder);
}

protobuf_c_boolean
protobuf_c_json_parser_finish(ProtobufCJsonParser *r)
{
	if (r->error.code != PROTOBUF_C_JSON_ERROR_NONE)
		return 0;
	if (r->state == ST_C_LINE && r->resume == ST_TOP) {
		/* a // comment may end the input */
	} else if (r->state != ST_TOP) {
		token_start(r, r->consumed);
		return token_error(r, PROTOBUF_C_JSON_ERROR_INCOMPLETE,
				   r->state >= ST_C_SLASH ? "the input ends inside a comment" :
							    "the input ends inside a value");
	}
	if ((r->flags & PROTOBUF_C_JSON_PARSER_SINGLE_VALUE) && r->n_values == 0) {
		token_start(r, r->consumed);
		return token_error(r, PROTOBUF_C_JSON_ERROR_INCOMPLETE, "the input holds no value");
	}
	return 1;
}

/* ------------------------------------------------------------------ */
/* the parser */

ProtobufCJsonParser *
protobuf_c_json_parser_new(const ProtobufCJsonParserOptions *options)
{
	ProtobufCJsonParserOptions o;
	BuilderOptions bo = { 0 };
	ProtobufCJsonParser *r;
	ProtobufCAllocator *a;
	JsonWkt kind;

	if (options == NULL)
		return NULL;
	memset(&o, 0, sizeof o);
	memcpy(&o, options, options->struct_size < sizeof o ? options->struct_size : sizeof o);
	if (o.descriptor == NULL)
		return NULL;
	a = o.allocator != NULL ? o.allocator : &sys_allocator;
	r = a->alloc(a->allocator_data, sizeof *r);
	if (r == NULL)
		return NULL;
	memset(r, 0, sizeof *r);
	r->alloc = a;
	r->on_message = o.on_message;
	r->user_data = o.user_data;
	r->flags = o.flags;
	r->secure = (o.flags & PROTOBUF_C_JSON_PARSER_SECURE) != 0;
	r->max_depth = o.max_depth != 0 ? o.max_depth : DEFAULT_MAX_DEPTH;
	r->max_value = o.max_value_size != 0 ? o.max_value_size : DEFAULT_MAX_VALUE;
	kind = json_wkt_kind(o.descriptor);
	r->root_ok = json_wkt_is_object(kind);
	r->line = 1;
	r->stack = a->alloc(a->allocator_data, r->max_depth / 8 + 1);
	if (r->stack == NULL) {
		a->free(a->allocator_data, r);
		return NULL;
	}
	/* The builder counts messages that the JSON has no braces for (a Value
	 * in a Struct is three), so it is given room: the limit is the lexer's. */
	bo.flags = o.flags;
	bo.max_depth = r->max_depth * 3 + 3;
	bo.allocator = a;
	bo.resolve = o.resolve;
	bo.resolve_data = o.resolve_data;
	if (!builder_init(&r->builder, o.descriptor, &bo)) {
		a->free(a->allocator_data, r->stack);
		a->free(a->allocator_data, r);
		return NULL;
	}
	return r;
}

void
protobuf_c_json_parser_reset(ProtobufCJsonParser *r)
{
	builder_reset(&r->builder);
	memset(&r->error, 0, sizeof r->error);
	r->state = r->resume = ST_TOP;
	r->str_key = r->str_started = r->str_escaped = r->str_nonascii = false;
	r->esc = 0;
	r->num_state = 0;
	r->num_started = false;
	r->lit = NULL;
	r->lit_kind = 0;
	r->depth = 0;
	r->consumed = 0;
	r->line = 1;
	r->line_start = 0;
	r->tok_off = 0;
	r->v_off = 0;
	r->n_values = 0;
}

const ProtobufCJsonError *
protobuf_c_json_parser_error(const ProtobufCJsonParser *r)
{
	return &r->error;
}

void
protobuf_c_json_parser_free(ProtobufCJsonParser *r)
{
	ProtobufCAllocator *a;

	if (r == NULL)
		return;
	a = r->alloc;
	builder_clear(&r->builder);
	if (r->secure && r->stack != NULL)
		wipe(r->stack, r->max_depth / 8 + 1);
	a->free(a->allocator_data, r->stack);
	if (r->secure)
		wipe(r, sizeof *r);
	a->free(a->allocator_data, r);
}

const ProtobufCMessageDescriptor *
protobuf_c_json_resolve_in_list(void *list, const char *type_name)
{
	const ProtobufCJsonDescriptorList *l = list;
	size_t i;

	if (l == NULL || type_name == NULL)
		return NULL;
	for (i = 0; i < l->n_descriptors; i++)
		if (l->descriptors[i] != NULL && l->descriptors[i]->name != NULL &&
		    strcmp(l->descriptors[i]->name, type_name) == 0)
			return l->descriptors[i];
	return NULL;
}
