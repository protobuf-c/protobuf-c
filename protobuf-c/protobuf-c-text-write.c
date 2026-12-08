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
 * Writing messages in the text format (the inverse of protobuf-c-text.c).
 */

#include <inttypes.h>
#include <locale.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "protobuf-c-text.h"

#define MAX_WRITE_DEPTH 500

typedef struct {
	ProtobufCBuffer *buffer;
	unsigned flags;
	unsigned depth;
	ProtobufCJsonResolveFn resolve;
	void *resolve_data;
	size_t n_fields;		/* written so far */
	size_t n;
	char buf[512];
} Out;

static void
wipe(void *p, size_t n)
{
	volatile unsigned char *v = p;

	while (n-- > 0)
		*v++ = 0;
#if defined(__GNUC__)
	__asm__ __volatile__("" : : "r"(p) : "memory");
#endif
}

/* An allocator that zeroes what it frees. */
typedef struct {
	size_t size;
	size_t pad;
} WipeHeader;

static void *
wipe_alloc(void *data, size_t size)
{
	WipeHeader *h = malloc(sizeof *h + size);

	(void) data;
	if (h == NULL)
		return NULL;
	h->size = size;
	return h + 1;
}

static void
wipe_free(void *data, void *p)
{
	WipeHeader *h;

	(void) data;
	if (p == NULL)
		return;
	h = (WipeHeader *) p - 1;
	wipe(h, sizeof *h + h->size);
	free(h);
}

static ProtobufCAllocator wiping_allocator = { wipe_alloc, wipe_free, NULL };

static int
secure(const Out *o)
{
	return (o->flags & PROTOBUF_C_TEXT_WRITE_SECURE) != 0;
}

static void
out_flush(Out *o)
{
	if (o->n > 0) {
		o->buffer->append(o->buffer, o->n, (const uint8_t *) o->buf);
		o->n = 0;
	}
}

static void
out_put(Out *o, char c)
{
	if (o->n == sizeof o->buf)
		out_flush(o);
	o->buf[o->n++] = c;
}

static void
out_write(Out *o, const char *s, size_t n)
{
	if (n >= sizeof o->buf) {
		out_flush(o);
		o->buffer->append(o->buffer, n, (const uint8_t *) s);
		return;
	}
	if (o->n + n > sizeof o->buf)
		out_flush(o);
	memcpy(o->buf + o->n, s, n);
	o->n += n;
}

static void
out_str(Out *o, const char *s)
{
	out_write(o, s, strlen(s));
}

/* ---- layout ---- */

static int
single_line(const Out *o)
{
	return (o->flags & PROTOBUF_C_TEXT_WRITE_SINGLE_LINE) != 0;
}

/* Before a field: its line's indentation, or the space between fields. */
static void
begin_field(Out *o, int *first)
{
	unsigned i;

	if (single_line(o)) {
		/* between fields, and after the "{" of a message */
		if (!*first || o->depth > 0)
			out_put(o, ' ');
	} else {
		for (i = 0; i < o->depth; i++) {
			out_put(o, ' ');
			out_put(o, ' ');
		}
	}
	*first = 0;
	o->n_fields++;
}

static void
end_field(Out *o)
{
	if (!single_line(o))
		out_put(o, '\n');
}

/* ---- scalars ---- */

/* A string or bytes, quoted and escaped. For a `string`, valid UTF-8 may be
 * kept as it is; the rest is octal. False if a `string` is not valid UTF-8. */
static int
write_quoted(Out *o, const char *s, size_t len, int is_string)
{
	size_t i;
	int keep_utf8 = is_string && (o->flags & PROTOBUF_C_TEXT_WRITE_UTF8);

	if (is_string && !protobuf_c_validate_utf8_strict(len, s))
		return 0;
	out_put(o, '"');
	for (i = 0; i < len; i++) {
		unsigned char c = (unsigned char) s[i];

		switch (c) {
		case '\n': out_write(o, "\\n", 2); break;
		case '\r': out_write(o, "\\r", 2); break;
		case '\t': out_write(o, "\\t", 2); break;
		case '"': out_write(o, "\\\"", 2); break;
		case '\'': out_write(o, "\\'", 2); break;
		case '\\': out_write(o, "\\\\", 2); break;
		default:
			if (c >= 0x20 && c < 0x7f) {
				out_put(o, (char) c);
			} else if (c >= 0x80 && keep_utf8) {
				out_put(o, (char) c);		/* the string is valid */
			} else {
				char e[4] = { '\\', (char) ('0' + (c >> 6)),
					      (char) ('0' + ((c >> 3) & 7)),
					      (char) ('0' + (c & 7)) };

				out_write(o, e, 4);
			}
		}
	}
	out_put(o, '"');
	return 1;
}

static void
write_int(Out *o, int64_t v)
{
	char t[32];
	int n = snprintf(t, sizeof t, "%" PRId64, v);

	out_write(o, t, (size_t) n);
	if (secure(o))
		wipe(t, sizeof t);
}

static void
write_uint(Out *o, uint64_t v)
{
	char t[32];
	int n = snprintf(t, sizeof t, "%" PRIu64, v);

	out_write(o, t, (size_t) n);
	if (secure(o))
		wipe(t, sizeof t);
}

/* The shortest text that reads back as the same number. */
static void
write_floating(Out *o, double d, int is_float)
{
	char t[48];
	int p, max = is_float ? 9 : 17;
	const char *point = localeconv()->decimal_point;
	size_t plen = strlen(point), n;

	if (isnan(d)) {
		out_str(o, "nan");
		return;
	}
	if (isinf(d)) {
		out_str(o, d < 0 ? "-inf" : "inf");
		return;
	}
	for (p = 1; p <= max; p++) {
		snprintf(t, sizeof t, "%.*g", p, d);
		if (is_float ? strtof(t, NULL) == (float) d : strtod(t, NULL) == d)
			break;
	}
	n = strlen(t);
	if (plen > 0 && !(plen == 1 && point[0] == '.')) {
		char *q = strstr(t, point);

		if (q != NULL) {
			*q = '.';
			memmove(q + 1, q + plen, n - (size_t) (q - t) - plen + 1);
			n = strlen(t);
		}
	}
	out_write(o, t, n);
	if (secure(o))
		wipe(t, sizeof t);
}

static int
write_message(Out *o, const ProtobufCMessage *m);

/* A string or a message that the struct holds as a ProtobufCBinaryData (see
 * PROTOBUF_C_FIELD_FLAG_REPRESENTED_AS_BINARY_DATA). */
static inline int
stored_as_binary(const ProtobufCFieldDescriptor *f)
{
	return (f->flags & PROTOBUF_C_FIELD_FLAG_REPRESENTED_AS_BINARY_DATA) != 0 &&
	       (f->type == PROTOBUF_C_TYPE_STRING ||
		f->type == PROTOBUF_C_TYPE_MESSAGE);
}

/* One value of field `f` at `p`, after "name: " (or, for a message, after the
 * name). */
static int
write_value(Out *o, const ProtobufCFieldDescriptor *f, const void *p)
{
	if (stored_as_binary(f)) {
		const ProtobufCBinaryData *bd = p;
		ProtobufCFieldDescriptor plain = *f;
		ProtobufCAllocator *alloc = secure(o) ? &wiping_allocator : NULL;
		ProtobufCMessage *m;
		int ok;

		if (f->type == PROTOBUF_C_TYPE_STRING)
			return write_quoted(o, bd->len > 0 ? (const char *) bd->data : "",
					    bd->len, 1);
		/* a serialized message: it has to be read to be written */
		m = protobuf_c_message_unpack(f->descriptor, alloc, bd->len,
					      bd->len > 0 ? bd->data : (const uint8_t *) "");
		if (m == NULL)
			return 0;
		plain.flags &= ~(uint32_t) PROTOBUF_C_FIELD_FLAG_REPRESENTED_AS_BINARY_DATA;
		ok = write_value(o, &plain, &m);
		protobuf_c_message_free_unpacked(m, alloc);
		return ok;
	}

	switch (f->type) {
	case PROTOBUF_C_TYPE_INT32: case PROTOBUF_C_TYPE_SINT32: case PROTOBUF_C_TYPE_SFIXED32: {
		int32_t v;

		memcpy(&v, p, 4);
		write_int(o, v);
		return 1;
	}
	case PROTOBUF_C_TYPE_UINT32: case PROTOBUF_C_TYPE_FIXED32: {
		uint32_t v;

		memcpy(&v, p, 4);
		write_uint(o, v);
		return 1;
	}
	case PROTOBUF_C_TYPE_INT64: case PROTOBUF_C_TYPE_SINT64: case PROTOBUF_C_TYPE_SFIXED64: {
		int64_t v;

		memcpy(&v, p, 8);
		write_int(o, v);
		return 1;
	}
	case PROTOBUF_C_TYPE_UINT64: case PROTOBUF_C_TYPE_FIXED64: {
		uint64_t v;

		memcpy(&v, p, 8);
		write_uint(o, v);
		return 1;
	}
	case PROTOBUF_C_TYPE_FLOAT: {
		float v;

		memcpy(&v, p, 4);
		write_floating(o, (double) v, 1);
		return 1;
	}
	case PROTOBUF_C_TYPE_DOUBLE: {
		double v;

		memcpy(&v, p, 8);
		write_floating(o, v, 0);
		return 1;
	}
	case PROTOBUF_C_TYPE_BOOL:
		out_str(o, *(const protobuf_c_boolean *) p ? "true" : "false");
		return 1;
	case PROTOBUF_C_TYPE_ENUM: {
		int32_t v;
		const ProtobufCEnumValue *ev = NULL;

		memcpy(&v, p, 4);
		if (f->descriptor != NULL)
			ev = protobuf_c_enum_descriptor_get_value(f->descriptor, v);
		if (ev != NULL)
			out_str(o, ev->name);
		else
			write_int(o, v);
		return 1;
	}
	case PROTOBUF_C_TYPE_STRING: {
		const char *s = *(const char *const *) p;

		return write_quoted(o, s != NULL ? s : "", s != NULL ? strlen(s) : 0, 1);
	}
	case PROTOBUF_C_TYPE_BYTES: {
		const ProtobufCBinaryData *bd = p;

		return write_quoted(o, (const char *) bd->data, bd->len, 0);
	}
	case PROTOBUF_C_TYPE_MESSAGE: {
		const ProtobufCMessage *m = *(const ProtobufCMessage *const *) p;

		/* the message, with its braces */
		size_t before = o->n_fields;

		out_str(o, single_line(o) ? "{" : "{\n");
		o->depth++;
		if (m != NULL) {
			if (!write_message(o, m))
				return 0;
		}
		o->depth--;
		if (single_line(o)) {
			if (o->n_fields != before)	/* { a: 1 b: 2 } */
				out_put(o, ' ');
		} else {
			unsigned i;

			for (i = 0; i < o->depth; i++)
				out_write(o, "  ", 2);
		}
		out_put(o, '}');
		return 1;
	}
	}
	return 0;
}

/* ---- fields ---- */

static int
zeroish(const ProtobufCFieldDescriptor *f, const void *p)
{
	if (stored_as_binary(f)) {
		const ProtobufCBinaryData *bd = p;

		return f->type == PROTOBUF_C_TYPE_MESSAGE
		       ? bd->data == NULL && bd->len == 0 : bd->len == 0;
	}
	switch (f->type) {
	case PROTOBUF_C_TYPE_BOOL:
		return *(const protobuf_c_boolean *) p == 0;
	case PROTOBUF_C_TYPE_ENUM:
	case PROTOBUF_C_TYPE_SINT32: case PROTOBUF_C_TYPE_INT32: case PROTOBUF_C_TYPE_UINT32:
	case PROTOBUF_C_TYPE_SFIXED32: case PROTOBUF_C_TYPE_FIXED32:
		return *(const uint32_t *) p == 0;
	case PROTOBUF_C_TYPE_SINT64: case PROTOBUF_C_TYPE_INT64: case PROTOBUF_C_TYPE_UINT64:
	case PROTOBUF_C_TYPE_SFIXED64: case PROTOBUF_C_TYPE_FIXED64:
		return *(const uint64_t *) p == 0;
	case PROTOBUF_C_TYPE_FLOAT:
		return *(const float *) p == 0;
	case PROTOBUF_C_TYPE_DOUBLE:
		return *(const double *) p == 0;
	case PROTOBUF_C_TYPE_STRING:
		return *(const char *const *) p == NULL || **(const char *const *) p == '\0';
	case PROTOBUF_C_TYPE_BYTES:
		return ((const ProtobufCBinaryData *) p)->len == 0;
	case PROTOBUF_C_TYPE_MESSAGE:
		return *(const void *const *) p == NULL;
	}
	return 1;
}

/* The same decisions as protobuf_c_message_pack(). */
static int
field_is_written(const Out *o, const ProtobufCMessage *m, const ProtobufCFieldDescriptor *f)
{
	const char *member = (const char *) m + f->offset;
	const char *q = (const char *) m + f->quantifier_offset;
	int ptr_type = !stored_as_binary(f) &&
		       (f->type == PROTOBUF_C_TYPE_MESSAGE || f->type == PROTOBUF_C_TYPE_STRING);

	if (f->label == PROTOBUF_C_LABEL_REQUIRED)
		return 1;
	if (f->label == PROTOBUF_C_LABEL_REPEATED)
		return *(const size_t *) q > 0;
	if (f->flags & PROTOBUF_C_FIELD_FLAG_ONEOF) {
		if (*(const uint32_t *) q != f->id)
			return 0;
		if (ptr_type) {
			const void *ptr = *(const void *const *) member;

			return ptr != NULL && ptr != f->default_value;
		}
		return 1;
	}
	if (f->label == PROTOBUF_C_LABEL_OPTIONAL) {
		if (ptr_type) {
			const void *ptr = *(const void *const *) member;

			return ptr != NULL && ptr != f->default_value;
		}
		return *(const protobuf_c_boolean *) q != 0;
	}
	if (!zeroish(f, member))
		return 1;
	return (o->flags & PROTOBUF_C_TEXT_WRITE_EMIT_DEFAULTS) != 0 &&
	       f->type != PROTOBUF_C_TYPE_MESSAGE;
}

/* ---- sorting the entries of a map by key ---- */

static int
key_compare(const ProtobufCMessage *a, const ProtobufCMessage *b, const ProtobufCFieldDescriptor *kf)
{
	const char *pa = (const char *) a + kf->offset, *pb = (const char *) b + kf->offset;

	switch (kf->type) {
	case PROTOBUF_C_TYPE_STRING: {
		const char *sa = *(const char *const *) pa, *sb = *(const char *const *) pb;

		return strcmp(sa != NULL ? sa : "", sb != NULL ? sb : "");
	}
	case PROTOBUF_C_TYPE_BOOL:
		return (*(const protobuf_c_boolean *) pa != 0) - (*(const protobuf_c_boolean *) pb != 0);
	case PROTOBUF_C_TYPE_INT32: case PROTOBUF_C_TYPE_SINT32: case PROTOBUF_C_TYPE_SFIXED32: {
		int32_t x, y;

		memcpy(&x, pa, 4);
		memcpy(&y, pb, 4);
		return x < y ? -1 : x > y;
	}
	case PROTOBUF_C_TYPE_UINT32: case PROTOBUF_C_TYPE_FIXED32: {
		uint32_t x, y;

		memcpy(&x, pa, 4);
		memcpy(&y, pb, 4);
		return x < y ? -1 : x > y;
	}
	case PROTOBUF_C_TYPE_INT64: case PROTOBUF_C_TYPE_SINT64: case PROTOBUF_C_TYPE_SFIXED64: {
		int64_t x, y;

		memcpy(&x, pa, 8);
		memcpy(&y, pb, 8);
		return x < y ? -1 : x > y;
	}
	default: {
		uint64_t x, y;

		memcpy(&x, pa, 8);
		memcpy(&y, pb, 8);
		return x < y ? -1 : x > y;
	}
	}
}

/* Stable merge sort of the entries (pointers) by their keys. */
static void
sort_entries(const ProtobufCMessage **a, const ProtobufCMessage **tmp, size_t n,
	     const ProtobufCFieldDescriptor *kf)
{
	size_t mid, i, j, k;

	if (n < 2)
		return;
	mid = n / 2;
	sort_entries(a, tmp, mid, kf);
	sort_entries(a + mid, tmp, n - mid, kf);
	for (i = 0, j = mid, k = 0; i < mid && j < n; )
		tmp[k++] = key_compare(a[j], a[i], kf) < 0 ? a[j++] : a[i++];
	while (i < mid)
		tmp[k++] = a[i++];
	while (j < n)
		tmp[k++] = a[j++];
	memcpy(a, tmp, n * sizeof *a);
}

static size_t
element_size(ProtobufCType t)
{
	switch (t) {
	case PROTOBUF_C_TYPE_INT32: case PROTOBUF_C_TYPE_SINT32: case PROTOBUF_C_TYPE_SFIXED32:
	case PROTOBUF_C_TYPE_UINT32: case PROTOBUF_C_TYPE_FIXED32: case PROTOBUF_C_TYPE_FLOAT:
	case PROTOBUF_C_TYPE_ENUM:
		return 4;
	case PROTOBUF_C_TYPE_INT64: case PROTOBUF_C_TYPE_SINT64: case PROTOBUF_C_TYPE_SFIXED64:
	case PROTOBUF_C_TYPE_UINT64: case PROTOBUF_C_TYPE_FIXED64: case PROTOBUF_C_TYPE_DOUBLE:
		return 8;
	case PROTOBUF_C_TYPE_BOOL:
		return sizeof(protobuf_c_boolean);
	case PROTOBUF_C_TYPE_BYTES:
		return sizeof(ProtobufCBinaryData);
	default:
		return sizeof(void *);
	}
}

static int
write_field(Out *o, const ProtobufCMessage *m, const ProtobufCFieldDescriptor *f, int *first)
{
	const char *member = (const char *) m + f->offset;

	if (f->label != PROTOBUF_C_LABEL_REPEATED) {
		begin_field(o, first);
		out_str(o, f->name);
		out_str(o, f->type == PROTOBUF_C_TYPE_MESSAGE ? " " : ": ");
		if (!write_value(o, f, member))
			return 0;
		end_field(o);
		return 1;
	}
	{
		size_t n = *(const size_t *) ((const char *) m + f->quantifier_offset), i;
		const char *data = *(const char *const *) member;
		size_t es = element_size(stored_as_binary(f) ? PROTOBUF_C_TYPE_BYTES : f->type);
		const ProtobufCMessage **order = NULL, **tmp = NULL;

		if ((f->flags & PROTOBUF_C_FIELD_FLAG_MAP) && (o->flags & PROTOBUF_C_TEXT_WRITE_SORT_MAPS) &&
		    n > 1 && f->descriptor != NULL) {
			const ProtobufCMessageDescriptor *ed = f->descriptor;
			const ProtobufCFieldDescriptor *kf = NULL;
			unsigned k;

			for (k = 0; k < ed->n_fields; k++)
				if (ed->fields[k].id == 1)
					kf = &ed->fields[k];
			if (kf != NULL && kf->type != PROTOBUF_C_TYPE_MESSAGE &&
			    kf->type != PROTOBUF_C_TYPE_BYTES) {
				order = malloc(n * sizeof *order);
				tmp = malloc(n * sizeof *tmp);
				if (order == NULL || tmp == NULL) {
					free(order);
					free(tmp);
					return 0;
				}
				memcpy(order, data, n * sizeof *order);
				sort_entries(order, tmp, n, kf);
				free(tmp);
				tmp = NULL;
			}
		}
		if ((o->flags & PROTOBUF_C_TEXT_WRITE_LIST_SYNTAX) && f->type != PROTOBUF_C_TYPE_MESSAGE) {
			begin_field(o, first);
			out_str(o, f->name);
			out_str(o, ": [");
			for (i = 0; i < n; i++) {
				if (i > 0)
					out_str(o, ", ");
				if (!write_value(o, f, data + i * es))
					return 0;
			}
			out_put(o, ']');
			end_field(o);
			return 1;
		}
		for (i = 0; i < n; i++) {
			const void *elt = order != NULL ? (const void *) &order[i] : data + i * es;

			begin_field(o, first);
			out_str(o, f->name);
			out_str(o, f->type == PROTOBUF_C_TYPE_MESSAGE ? " " : ": ");
			if (!write_value(o, f, elt)) {
				free(order);
				return 0;
			}
			end_field(o);
		}
		free(order);
	}
	return 1;
}

/* An Any whose type the resolver knows: `[url] { ... }`. Returns 1 if written,
 * 0 if it is not to be written that way (so as ordinary fields), -1 on error. */
static int
write_any_expanded(Out *o, const ProtobufCMessage *m, int *first)
{
	const ProtobufCMessageDescriptor *d = m->descriptor, *ed;
	const ProtobufCFieldDescriptor *uf = NULL, *vf = NULL;
	unsigned i;
	const char *url, *slash;
	const ProtobufCBinaryData *bd;
	ProtobufCMessage *inner;
	ProtobufCAllocator *alloc = secure(o) ? &wiping_allocator : NULL;
	int ok;

	for (i = 0; i < d->n_fields; i++) {
		if (d->fields[i].id == 1 && d->fields[i].type == PROTOBUF_C_TYPE_STRING)
			uf = &d->fields[i];
		if (d->fields[i].id == 2 && d->fields[i].type == PROTOBUF_C_TYPE_BYTES)
			vf = &d->fields[i];
	}
	if (uf == NULL || vf == NULL || o->resolve == NULL)
		return 0;
	url = *(const char *const *) ((const char *) m + uf->offset);
	bd = (const ProtobufCBinaryData *) ((const char *) m + vf->offset);
	slash = url != NULL ? strrchr(url, '/') : NULL;
	if (slash == NULL || slash[1] == '\0' || strpbrk(url, " \t\r\n[]{}") != NULL)
		return 0;
	ed = o->resolve(o->resolve_data, slash + 1);
	if (ed == NULL)
		return 0;
	inner = protobuf_c_message_unpack(ed, alloc, bd->len, bd->data);
	if (inner == NULL)
		return 0;
	begin_field(o, first);
	out_put(o, '[');
	out_str(o, url);
	out_str(o, "] ");
	ok = write_value(o, &(ProtobufCFieldDescriptor) { "", 0, PROTOBUF_C_LABEL_OPTIONAL,
							   PROTOBUF_C_TYPE_MESSAGE, 0, 0, NULL, NULL, 0, 0, NULL, NULL },
			 &inner);
	protobuf_c_message_free_unpacked(inner, alloc);
	if (!ok)
		return -1;
	end_field(o);
	return 1;
}

static int
write_message(Out *o, const ProtobufCMessage *m)
{
	const ProtobufCMessageDescriptor *d = m->descriptor;
	unsigned i;
	int first = 1;

	if (d == NULL || o->depth >= MAX_WRITE_DEPTH ||
	    (d->n_fields > 0 && d->fields[0].name == NULL))
		return 0;
	if ((o->flags & PROTOBUF_C_TEXT_WRITE_EXPAND_ANY) && d->name != NULL &&
	    strcmp(d->name, "google.protobuf.Any") == 0) {
		int rc = write_any_expanded(o, m, &first);

		if (rc < 0)
			return 0;
		if (rc > 0)
			return 1;
	}
	for (i = 0; i < d->n_fields; i++) {
		const ProtobufCFieldDescriptor *f = d->fields + i;

		if (field_is_written(o, m, f) && !write_field(o, m, f, &first))
			return 0;
	}
	return 1;
}

protobuf_c_boolean
protobuf_c_text_write(const ProtobufCMessage *message, ProtobufCBuffer *buffer,
		      const ProtobufCTextWriteOptions *options)
{
	ProtobufCTextWriteOptions opt;
	Out o;
	int ok;

	if (message == NULL || buffer == NULL)
		return 0;
	memset(&opt, 0, sizeof opt);
	if (options != NULL)
		memcpy(&opt, options,
		       options->struct_size < sizeof opt ? options->struct_size : sizeof opt);
	memset(&o, 0, sizeof o);
	o.buffer = buffer;
	o.flags = opt.flags;
	o.resolve = opt.resolve;
	o.resolve_data = opt.resolve_data;
	ok = write_message(&o, message);
	out_flush(&o);
	if (opt.flags & PROTOBUF_C_TEXT_WRITE_SECURE)
		wipe(o.buf, sizeof o.buf);
	return ok;
}
