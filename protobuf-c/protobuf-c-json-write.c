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
 * Writing messages as JSON (the inverse of protobuf-c-json.c).
 *
 * Output goes through a small stack buffer to the caller's ProtobufCBuffer,
 * which has no way to fail, so the only errors are those of the message:
 * invalid UTF-8, well-known types, missing names, too deep.
 */

#include <inttypes.h>
#include <locale.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "protobuf-c-json.h"
#include "protobuf-c-json-internal.h"

#define MAX_WRITE_DEPTH 500

/* Zero memory so that the compiler cannot drop the stores. */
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

static void *
sys_alloc(void *data, size_t size)
{
	(void) data;
	return malloc(size);
}

static void
sys_free(void *data, void *p)
{
	(void) data;
	free(p);
}

static ProtobufCAllocator sys_allocator = { sys_alloc, sys_free, NULL };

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

typedef struct {
	ProtobufCBuffer *buffer;
	unsigned flags;
	unsigned depth;
	ProtobufCJsonResolveFn resolve;
	void *resolve_data;
	size_t n;
	char buf[512];
} Out;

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

static void
newline_indent(Out *o)
{
	unsigned i;

	if (!(o->flags & PROTOBUF_C_JSON_WRITE_PRETTY))
		return;
	out_put(o, '\n');
	for (i = 0; i < o->depth; i++) {
		out_put(o, ' ');
		out_put(o, ' ');
	}
}

/* Start of a member or element of a container: the comma, the line. */
static void
begin_item(Out *o, int *first)
{
	if (!*first)
		out_put(o, ',');
	*first = 0;
	newline_indent(o);
}

static void
end_container(Out *o, int first, char close)
{
	o->depth--;
	if (!first)
		newline_indent(o);
	out_put(o, close);
}

/* ---- scalars ---- */

/* A string, quoted and escaped. False if it is not valid UTF-8. */
static int
write_string(Out *o, const char *s, size_t len)
{
	static const char hex[] = "0123456789abcdef";
	size_t i;

	if (!protobuf_c_validate_utf8_strict(len, s))
		return 0;
	out_put(o, '"');
	for (i = 0; i < len; i++) {
		unsigned char c = (unsigned char) s[i];

		switch (c) {
		case '"': out_write(o, "\\\"", 2); break;
		case '\\': out_write(o, "\\\\", 2); break;
		case '\n': out_write(o, "\\n", 2); break;
		case '\r': out_write(o, "\\r", 2); break;
		case '\t': out_write(o, "\\t", 2); break;
		case '\b': out_write(o, "\\b", 2); break;
		case '\f': out_write(o, "\\f", 2); break;
		default:
			if (c < 0x20) {
				char e[6] = { '\\', 'u', '0', '0',
					      hex[c >> 4], hex[c & 15] };

				out_write(o, e, 6);
			} else {
				out_put(o, (char) c);
			}
		}
	}
	out_put(o, '"');
	return 1;
}

static void
write_base64(Out *o, const uint8_t *p, size_t n)
{
	static const char a[] =
		"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

	out_put(o, '"');
	while (n > 0) {
		unsigned v = (unsigned) p[0] << 16;
		size_t take = n < 3 ? n : 3;

		if (n > 1)
			v |= (unsigned) p[1] << 8;
		if (n > 2)
			v |= p[2];
		out_put(o, a[v >> 18]);
		out_put(o, a[(v >> 12) & 63]);
		out_put(o, n > 1 ? a[(v >> 6) & 63] : '=');
		out_put(o, n > 2 ? a[v & 63] : '=');
		p += take;
		n -= take;
	}
	out_put(o, '"');
}

static void
write_signed(Out *o, int64_t v, int quoted)
{
	char t[32];
	int n = snprintf(t, sizeof t, "%" PRId64, v);

	if (quoted)
		out_put(o, '"');
	out_write(o, t, (size_t) n);
	if (quoted)
		out_put(o, '"');
	if (o->flags & PROTOBUF_C_JSON_WRITE_SECURE)
		wipe(t, sizeof t);
}

static void
write_unsigned(Out *o, uint64_t v, int quoted)
{
	char t[32];
	int n = snprintf(t, sizeof t, "%" PRIu64, v);

	if (quoted)
		out_put(o, '"');
	out_write(o, t, (size_t) n);
	if (quoted)
		out_put(o, '"');
	if (o->flags & PROTOBUF_C_JSON_WRITE_SECURE)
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
		out_str(o, "\"NaN\"");
		return;
	}
	if (isinf(d)) {
		out_str(o, d < 0 ? "\"-Infinity\"" : "\"Infinity\"");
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

		if (q != NULL) {		/* the locale's point: JSON has '.' */
			*q = '.';
			memmove(q + 1, q + plen, n - (size_t) (q - t) - plen + 1);
			n = strlen(t);
		}
	}
	out_write(o, t, n);
	if (o->flags & PROTOBUF_C_JSON_WRITE_SECURE)
		wipe(t, sizeof t);
}

/* ---- messages ---- */

static int write_message(Out *o, const ProtobufCMessage *m);
static int write_map(Out *o, const ProtobufCMessage *m, const ProtobufCFieldDescriptor *f);
static int write_array(Out *o, const ProtobufCMessage *m, const ProtobufCFieldDescriptor *f);

static const ProtobufCFieldDescriptor *
entry_field(const ProtobufCMessageDescriptor *entry, uint32_t id)
{
	unsigned i;

	for (i = 0; i < entry->n_fields; i++)
		if (entry->fields[i].id == id)
			return entry->fields + i;
	return NULL;
}

static int
is_signed_type(ProtobufCType t)
{
	return t == PROTOBUF_C_TYPE_INT32 || t == PROTOBUF_C_TYPE_SINT32 ||
	       t == PROTOBUF_C_TYPE_SFIXED32 || t == PROTOBUF_C_TYPE_INT64 ||
	       t == PROTOBUF_C_TYPE_SINT64 || t == PROTOBUF_C_TYPE_SFIXED64;
}

/* A string or a message that the struct holds as a ProtobufCBinaryData (see
 * PROTOBUF_C_FIELD_FLAG_REPRESENTED_AS_BINARY_DATA). */
static inline int
stored_as_binary(const ProtobufCFieldDescriptor *f)
{
	return (f->flags & PROTOBUF_C_FIELD_FLAG_REPRESENTED_AS_BINARY_DATA) != 0 &&
	       (f->type == PROTOBUF_C_TYPE_STRING ||
		f->type == PROTOBUF_C_TYPE_MESSAGE);
}

static int
write_binary(Out *o, const ProtobufCFieldDescriptor *f, const ProtobufCBinaryData *bd)
{
	ProtobufCAllocator *alloc =
		(o->flags & PROTOBUF_C_JSON_WRITE_SECURE) ? &wiping_allocator : NULL;
	ProtobufCMessage *m;
	int ok;

	if (f->type == PROTOBUF_C_TYPE_STRING)
		return write_string(o, bd->len > 0 ? (const char *) bd->data : "",
				    bd->len);
	/* a serialized message: it has to be read to be written */
	m = protobuf_c_message_unpack(f->descriptor, alloc, bd->len,
				      bd->len > 0 ? bd->data : (const uint8_t *) "");
	if (m == NULL)
		return 0;
	ok = write_message(o, m);
	protobuf_c_message_free_unpacked(m, alloc);
	return ok;
}

/* One element of field `f` at `p`. */
static int
write_element(Out *o, const ProtobufCFieldDescriptor *f, const void *p)
{
	if (stored_as_binary(f))
		return write_binary(o, f, p);
	switch (f->type) {
	case PROTOBUF_C_TYPE_INT32:
	case PROTOBUF_C_TYPE_SINT32:
	case PROTOBUF_C_TYPE_SFIXED32: {
		int32_t v;

		memcpy(&v, p, 4);
		write_signed(o, v, 0);
		return 1;
	}
	case PROTOBUF_C_TYPE_UINT32:
	case PROTOBUF_C_TYPE_FIXED32: {
		uint32_t v;

		memcpy(&v, p, 4);
		write_unsigned(o, v, 0);
		return 1;
	}
	case PROTOBUF_C_TYPE_INT64:
	case PROTOBUF_C_TYPE_SINT64:
	case PROTOBUF_C_TYPE_SFIXED64: {
		int64_t v;

		memcpy(&v, p, 8);
		write_signed(o, v, 1);
		return 1;
	}
	case PROTOBUF_C_TYPE_UINT64:
	case PROTOBUF_C_TYPE_FIXED64: {
		uint64_t v;

		memcpy(&v, p, 8);
		write_unsigned(o, v, 1);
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
		if (f->descriptor != NULL &&
		    ((const ProtobufCEnumDescriptor *) f->descriptor)->name != NULL &&
		    strcmp(((const ProtobufCEnumDescriptor *) f->descriptor)->name,
			   "google.protobuf.NullValue") == 0) {
			out_str(o, "null");
			return 1;
		}
		if (!(o->flags & PROTOBUF_C_JSON_WRITE_ENUMS_AS_NUMBERS) &&
		    f->descriptor != NULL)
			ev = protobuf_c_enum_descriptor_get_value(f->descriptor, v);
		if (ev != NULL)
			return write_string(o, ev->name, strlen(ev->name));
		write_signed(o, v, 0);
		return 1;
	}
	case PROTOBUF_C_TYPE_STRING: {
		const char *s = *(const char *const *) p;

		return write_string(o, s != NULL ? s : "", s != NULL ? strlen(s) : 0);
	}
	case PROTOBUF_C_TYPE_BYTES: {
		const ProtobufCBinaryData *bd = p;

		write_base64(o, bd->data, bd->len);
		return 1;
	}
	case PROTOBUF_C_TYPE_MESSAGE: {
		const ProtobufCMessage *m = *(const ProtobufCMessage *const *) p;

		if (m == NULL) {	/* an element that is not there: empty */
			const ProtobufCMessageDescriptor *d = f->descriptor;
			char *space;
			int ok;

			if (d == NULL)
				return 0;
			space = calloc(1, d->sizeof_message);
			if (space == NULL)
				return 0;
			protobuf_c_message_init(d, (ProtobufCMessage *) space);
			ok = write_message(o, (ProtobufCMessage *) space);
			free(space);
			return ok;
		}
		return write_message(o, m);
	}
	}
	return 0;
}

/* "name": */
static void
write_name(Out *o, const ProtobufCFieldDescriptor *f)
{
	const char *n = f->name;
	int proto = (o->flags & PROTOBUF_C_JSON_WRITE_PROTO_NAMES) != 0;
	int up = 0;

	if (!proto && f->json_name != NULL) {
		write_string(o, f->json_name, strlen(f->json_name));
	} else {
		out_put(o, '"');
		for (; *n != '\0'; n++) {
			char c = *n;

			if (!proto) {	/* lowerCamelCase, as protoc derives it */
				if (c == '_') {
					up = 1;
					continue;
				}
				if (up && c >= 'a' && c <= 'z')
					c = (char) (c - 'a' + 'A');
				up = 0;
			}
			out_put(o, c);
		}
		out_put(o, '"');
	}
	out_put(o, ':');
	if (o->flags & PROTOBUF_C_JSON_WRITE_PRETTY)
		out_put(o, ' ');
}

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
	case PROTOBUF_C_TYPE_SINT32:
	case PROTOBUF_C_TYPE_INT32:
	case PROTOBUF_C_TYPE_UINT32:
	case PROTOBUF_C_TYPE_SFIXED32:
	case PROTOBUF_C_TYPE_FIXED32:
		return *(const uint32_t *) p == 0;
	case PROTOBUF_C_TYPE_SINT64:
	case PROTOBUF_C_TYPE_INT64:
	case PROTOBUF_C_TYPE_UINT64:
	case PROTOBUF_C_TYPE_SFIXED64:
	case PROTOBUF_C_TYPE_FIXED64:
		return *(const uint64_t *) p == 0;
	case PROTOBUF_C_TYPE_FLOAT:
		return *(const float *) p == 0;
	case PROTOBUF_C_TYPE_DOUBLE:
		return *(const double *) p == 0;
	case PROTOBUF_C_TYPE_STRING:
		return *(const char *const *) p == NULL ||
		       **(const char *const *) p == '\0';
	case PROTOBUF_C_TYPE_BYTES:
	case PROTOBUF_C_TYPE_MESSAGE:
		return *(const void *const *) p == NULL;
	}
	return 1;
}

/* The same decisions as protobuf_c_message_pack(). */
static int
field_is_written(const Out *o, const ProtobufCMessage *m,
		 const ProtobufCFieldDescriptor *f)
{
	const char *member = (const char *) m + f->offset;
	const char *q = (const char *) m + f->quantifier_offset;
	int ptr_type = !stored_as_binary(f) &&
		       (f->type == PROTOBUF_C_TYPE_MESSAGE ||
			f->type == PROTOBUF_C_TYPE_STRING);

	if (f->label == PROTOBUF_C_LABEL_REQUIRED)
		return 1;
	if (f->label == PROTOBUF_C_LABEL_REPEATED)
		return *(const size_t *) q > 0 ||
		       (o->flags & PROTOBUF_C_JSON_WRITE_EMIT_DEFAULTS) != 0;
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
	/* no label: proto3 */
	if (!zeroish(f, member))
		return 1;
	return (o->flags & PROTOBUF_C_JSON_WRITE_EMIT_DEFAULTS) != 0 &&
	       f->type != PROTOBUF_C_TYPE_MESSAGE;
}

static int
write_map(Out *o, const ProtobufCMessage *m, const ProtobufCFieldDescriptor *f)
{
	size_t n = *(const size_t *) ((const char *) m + f->quantifier_offset), i;
	const ProtobufCMessage *const *entries =
		*(const ProtobufCMessage *const *const *) ((const char *) m + f->offset);
	const ProtobufCMessageDescriptor *ed = f->descriptor;
	const ProtobufCFieldDescriptor *kf, *vf;
	int first = 1;

	if (ed == NULL || (kf = entry_field(ed, 1)) == NULL ||
	    (vf = entry_field(ed, 2)) == NULL)
		return 0;
	out_put(o, '{');
	o->depth++;
	for (i = 0; i < n; i++) {
		const char *kp = (const char *) entries[i] + kf->offset;
		char t[32];

		begin_item(o, &first);
		switch (kf->type) {
		case PROTOBUF_C_TYPE_STRING: {
			const char *s = *(const char *const *) kp;

			if (!write_string(o, s != NULL ? s : "",
					  s != NULL ? strlen(s) : 0))
				return 0;
			break;
		}
		case PROTOBUF_C_TYPE_BOOL:
			out_str(o, *(const protobuf_c_boolean *) kp ?
				   "\"true\"" : "\"false\"");
			break;
		case PROTOBUF_C_TYPE_FLOAT:
		case PROTOBUF_C_TYPE_DOUBLE:
		case PROTOBUF_C_TYPE_BYTES:
		case PROTOBUF_C_TYPE_MESSAGE:
		case PROTOBUF_C_TYPE_ENUM:
			return 0;
		default:
			if (is_signed_type(kf->type)) {
				int64_t v;

				if (kf->type == PROTOBUF_C_TYPE_INT32 ||
				    kf->type == PROTOBUF_C_TYPE_SINT32 ||
				    kf->type == PROTOBUF_C_TYPE_SFIXED32) {
					int32_t v32;

					memcpy(&v32, kp, 4);
					v = v32;
				} else {
					memcpy(&v, kp, 8);
				}
				snprintf(t, sizeof t, "\"%" PRId64 "\"", v);
			} else {
				uint64_t v;

				if (kf->type == PROTOBUF_C_TYPE_UINT32 ||
				    kf->type == PROTOBUF_C_TYPE_FIXED32) {
					uint32_t v32;

					memcpy(&v32, kp, 4);
					v = v32;
				} else {
					memcpy(&v, kp, 8);
				}
				snprintf(t, sizeof t, "\"%" PRIu64 "\"", v);
			}
			out_str(o, t);
		}
		out_put(o, ':');
		if (o->flags & PROTOBUF_C_JSON_WRITE_PRETTY)
			out_put(o, ' ');
		if (!write_element(o, vf, (const char *) entries[i] + vf->offset))
			return 0;
	}
	end_container(o, first, '}');
	return 1;
}

static int
write_array(Out *o, const ProtobufCMessage *m, const ProtobufCFieldDescriptor *f)
{
	size_t n = *(const size_t *) ((const char *) m + f->quantifier_offset), i;
	const char *data = *(const char *const *) ((const char *) m + f->offset);
	size_t elt;
	int first = 1;

	switch (stored_as_binary(f) ? PROTOBUF_C_TYPE_BYTES : f->type) {
	case PROTOBUF_C_TYPE_INT32: case PROTOBUF_C_TYPE_SINT32:
	case PROTOBUF_C_TYPE_SFIXED32: case PROTOBUF_C_TYPE_UINT32:
	case PROTOBUF_C_TYPE_FIXED32: case PROTOBUF_C_TYPE_FLOAT:
	case PROTOBUF_C_TYPE_ENUM:
		elt = 4;
		break;
	case PROTOBUF_C_TYPE_INT64: case PROTOBUF_C_TYPE_SINT64:
	case PROTOBUF_C_TYPE_SFIXED64: case PROTOBUF_C_TYPE_UINT64:
	case PROTOBUF_C_TYPE_FIXED64: case PROTOBUF_C_TYPE_DOUBLE:
		elt = 8;
		break;
	case PROTOBUF_C_TYPE_BOOL:
		elt = sizeof(protobuf_c_boolean);
		break;
	case PROTOBUF_C_TYPE_BYTES:
		elt = sizeof(ProtobufCBinaryData);
		break;
	default:
		elt = sizeof(void *);
	}
	out_put(o, '[');
	o->depth++;
	for (i = 0; i < n; i++) {
		begin_item(o, &first);
		if (!write_element(o, f, data + i * elt))
			return 0;
	}
	end_container(o, first, ']');
	return 1;
}

/* An object of the fields of `m`, preceded by "@type" if `type_url`. */
static int
write_object(Out *o, const ProtobufCMessage *m, const char *type_url)
{
	const ProtobufCMessageDescriptor *d = m->descriptor;
	unsigned i;
	int first = 1;

	if (d == NULL || (d->n_fields > 0 && d->fields[0].name == NULL))
		return 0;
	out_put(o, '{');
	o->depth++;
	if (type_url != NULL) {
		begin_item(o, &first);
		out_str(o, "\"@type\":");
		if (o->flags & PROTOBUF_C_JSON_WRITE_PRETTY)
			out_put(o, ' ');
		if (!write_string(o, type_url, strlen(type_url)))
			return 0;
	}
	for (i = 0; i < d->n_fields; i++) {
		const ProtobufCFieldDescriptor *f = d->fields + i;
		const char *member = (const char *) m + f->offset;

		if (!field_is_written(o, m, f))
			continue;
		begin_item(o, &first);
		write_name(o, f);
		if (f->label == PROTOBUF_C_LABEL_REPEATED) {
			if (!((f->flags & PROTOBUF_C_FIELD_FLAG_MAP) ?
			      write_map(o, m, f) : write_array(o, m, f)))
				return 0;
		} else if (f->type == PROTOBUF_C_TYPE_STRING &&
			   !stored_as_binary(f) &&
			   *(const char *const *) member == NULL) {
			out_str(o, "\"\"");	/* an empty string that is wanted */
		} else if (!write_element(o, f, member)) {
			return 0;
		}
	}
	end_container(o, first, '}');
	return 1;
}


/* ---- well-known types ---- */

static int
bad(void)
{
	return 0;
}

static void
write_fraction(Out *o, int32_t nanos)
{
	char t[16];
	int n;

	if (nanos == 0)
		return;
	if (nanos % 1000000 == 0)
		n = snprintf(t, sizeof t, ".%03d", (int) (nanos / 1000000));
	else if (nanos % 1000 == 0)
		n = snprintf(t, sizeof t, ".%06d", (int) (nanos / 1000));
	else
		n = snprintf(t, sizeof t, ".%09d", (int) nanos);
	out_write(o, t, (size_t) n);
}

static int
write_timestamp(Out *o, const ProtobufCMessage *m)
{
	const ProtobufCMessageDescriptor *d = m->descriptor;
	const ProtobufCFieldDescriptor *sf = json_wkt_field(d, 1, PROTOBUF_C_TYPE_INT64);
	const ProtobufCFieldDescriptor *nf = json_wkt_field(d, 2, PROTOBUF_C_TYPE_INT32);
	int64_t secs, days, y;
	int32_t nanos;
	unsigned mo, da;
	char t[48];
	int n;

	if (sf == NULL || nf == NULL)
		return bad();
	memcpy(&secs, (const char *) m + sf->offset, 8);
	memcpy(&nanos, (const char *) m + nf->offset, 4);
	if (secs < JSON_MIN_TIMESTAMP_SECONDS || secs > JSON_MAX_TIMESTAMP_SECONDS ||
	    nanos < 0 || nanos > 999999999)
		return 0;
	days = secs / 86400;
	secs %= 86400;
	if (secs < 0) {
		secs += 86400;
		days--;
	}
	json_civil_from_days(days, &y, &mo, &da);
	n = snprintf(t, sizeof t, "\"%04d-%02u-%02uT%02d:%02d:%02d", (int) y, mo, da,
		     (int) (secs / 3600), (int) (secs / 60 % 60), (int) (secs % 60));
	out_write(o, t, (size_t) n);
	write_fraction(o, nanos);
	out_write(o, "Z\"", 2);
	return 1;
}

static int
write_duration(Out *o, const ProtobufCMessage *m)
{
	const ProtobufCMessageDescriptor *d = m->descriptor;
	const ProtobufCFieldDescriptor *sf = json_wkt_field(d, 1, PROTOBUF_C_TYPE_INT64);
	const ProtobufCFieldDescriptor *nf = json_wkt_field(d, 2, PROTOBUF_C_TYPE_INT32);
	int64_t secs;
	int32_t nanos;
	char t[32];
	int n;

	if (sf == NULL || nf == NULL)
		return bad();
	memcpy(&secs, (const char *) m + sf->offset, 8);
	memcpy(&nanos, (const char *) m + nf->offset, 4);
	if (secs < -JSON_MAX_DURATION_SECONDS || secs > JSON_MAX_DURATION_SECONDS ||
	    nanos < -999999999 || nanos > 999999999 ||
	    (secs > 0 && nanos < 0) || (secs < 0 && nanos > 0))
		return 0;
	out_put(o, '"');
	if (secs < 0 || nanos < 0) {
		out_put(o, '-');
		secs = -secs;
		nanos = -nanos;
	}
	n = snprintf(t, sizeof t, "%" PRId64, secs);
	out_write(o, t, (size_t) n);
	write_fraction(o, nanos);
	out_write(o, "s\"", 2);
	return 1;
}

static int
write_field_mask(Out *o, const ProtobufCMessage *m)
{
	const ProtobufCFieldDescriptor *pf =
		json_wkt_field(m->descriptor, 1, PROTOBUF_C_TYPE_STRING);
	size_t n, i;
	char *const *paths;

	if (pf == NULL || pf->label != PROTOBUF_C_LABEL_REPEATED)
		return bad();
	n = *(const size_t *) ((const char *) m + pf->quantifier_offset);
	paths = *(char *const *const *) ((const char *) m + pf->offset);
	out_put(o, '"');
	for (i = 0; i < n; i++) {
		const char *c;

		if (i > 0)
			out_put(o, ',');
		for (c = paths[i]; *c != '\0'; c++) {
			if (*c == '_') {		/* snake_case to camelCase */
				if (c[1] < 'a' || c[1] > 'z')
					return 0;
				out_put(o, (char) (*++c - 'a' + 'A'));
			} else if ((*c >= 'A' && *c <= 'Z') || *c == '"' ||
				   *c == '\\' || (unsigned char) *c < 0x20 ||
				   (unsigned char) *c >= 0x80) {
				return 0;	/* does not come back the same */
			} else {
				out_put(o, *c);
			}
		}
	}
	out_put(o, '"');
	return 1;
}

static int
write_value(Out *o, const ProtobufCMessage *m)
{
	const ProtobufCMessageDescriptor *d = m->descriptor;
	const ProtobufCFieldDescriptor *nullf = json_wkt_field(d, 1, PROTOBUF_C_TYPE_ENUM);
	const ProtobufCFieldDescriptor *numf = json_wkt_field(d, 2, PROTOBUF_C_TYPE_DOUBLE);
	const ProtobufCFieldDescriptor *strf = json_wkt_field(d, 3, PROTOBUF_C_TYPE_STRING);
	const ProtobufCFieldDescriptor *boolf = json_wkt_field(d, 4, PROTOBUF_C_TYPE_BOOL);
	const ProtobufCFieldDescriptor *structf = json_wkt_field(d, 5, PROTOBUF_C_TYPE_MESSAGE);
	const ProtobufCFieldDescriptor *listf = json_wkt_field(d, 6, PROTOBUF_C_TYPE_MESSAGE);
	uint32_t kase;

	if (!nullf || !numf || !strf || !boolf || !structf || !listf)
		return bad();
	kase = *(const uint32_t *) ((const char *) m + nullf->quantifier_offset);
	switch (kase) {
	case 2: {
		double v;

		memcpy(&v, (const char *) m + numf->offset, 8);
		if (isnan(v) || isinf(v))	/* JSON has no such number */
			return 0;
		write_floating(o, v, 0);
		return 1;
	}
	case 3:
		return write_element(o, strf, (const char *) m + strf->offset);
	case 4:
		out_str(o, *(const protobuf_c_boolean *) ((const char *) m + boolf->offset) ?
			   "true" : "false");
		return 1;
	case 5:
	case 6: {
		const ProtobufCFieldDescriptor *f = kase == 5 ? structf : listf;
		const ProtobufCMessage *sub =
			*(const ProtobufCMessage *const *) ((const char *) m + f->offset);

		if (sub == NULL) {
			out_str(o, kase == 5 ? "{}" : "[]");
			return 1;
		}
		return write_message(o, sub);
	}
	default:				/* 1, or not set */
		out_str(o, "null");
		return 1;
	}
}

static int
write_any(Out *o, const ProtobufCMessage *m)
{
	const ProtobufCMessageDescriptor *d = m->descriptor;
	const ProtobufCFieldDescriptor *uf = json_wkt_field(d, 1, PROTOBUF_C_TYPE_STRING);
	const ProtobufCFieldDescriptor *vf = json_wkt_field(d, 2, PROTOBUF_C_TYPE_BYTES);
	const char *url;
	const ProtobufCBinaryData *bd;
	const char *slash;
	const ProtobufCMessageDescriptor *ed;
	ProtobufCMessage *inner;
	JsonWkt kind;
	ProtobufCAllocator *alloc;
	int ok;

	if (uf == NULL || vf == NULL)
		return bad();
	url = *(const char *const *) ((const char *) m + uf->offset);
	bd = (const ProtobufCBinaryData *) ((const char *) m + vf->offset);
	if ((url == NULL || url[0] == '\0') && bd->len == 0) {
		out_str(o, "{}");
		return 1;
	}
	slash = url != NULL ? strrchr(url, '/') : NULL;
	if (slash == NULL || slash[1] == '\0' || o->resolve == NULL)
		return 0;
	ed = o->resolve(o->resolve_data, slash + 1);
	if (ed == NULL)
		return 0;
	alloc = (o->flags & PROTOBUF_C_JSON_WRITE_SECURE) ? &wiping_allocator : NULL;
	inner = protobuf_c_message_unpack(ed, alloc, bd->len, bd->data);
	if (inner == NULL)
		return 0;
	kind = json_wkt_kind(ed);
	if (kind == WKT_NONE || kind == WKT_EMPTY) {
		ok = write_object(o, inner, url);
	} else {
		int first = 1;

		out_put(o, '{');
		o->depth++;
		begin_item(o, &first);
		out_str(o, "\"@type\":");
		if (o->flags & PROTOBUF_C_JSON_WRITE_PRETTY)
			out_put(o, ' ');
		ok = write_string(o, url, strlen(url));
		if (ok) {
			begin_item(o, &first);
			out_str(o, "\"value\":");
			if (o->flags & PROTOBUF_C_JSON_WRITE_PRETTY)
				out_put(o, ' ');
			ok = write_message(o, inner);
		}
		if (ok)
			end_container(o, 0, '}');
	}
	protobuf_c_message_free_unpacked(inner, alloc);
	return ok;
}

static int
write_message(Out *o, const ProtobufCMessage *m)
{
	const ProtobufCMessageDescriptor *d = m->descriptor;
	const ProtobufCFieldDescriptor *f;

	if (d == NULL || o->depth >= MAX_WRITE_DEPTH)
		return 0;
	switch (json_wkt_kind(d)) {
	case WKT_TIMESTAMP:
		return write_timestamp(o, m);
	case WKT_DURATION:
		return write_duration(o, m);
	case WKT_FIELD_MASK:
		return write_field_mask(o, m);
	case WKT_WRAPPER: {
		unsigned i;

		f = NULL;
		for (i = 0; i < d->n_fields; i++)
			if (d->fields[i].id == 1)
				f = d->fields + i;
		if (f == NULL || f->label == PROTOBUF_C_LABEL_REPEATED ||
		    f->type == PROTOBUF_C_TYPE_MESSAGE)
			return bad();
		return write_element(o, f, (const char *) m + f->offset);
	}
	case WKT_STRUCT:
		f = json_wkt_field(d, 1, PROTOBUF_C_TYPE_MESSAGE);
		return f != NULL && write_map(o, m, f);
	case WKT_LIST_VALUE:
		f = json_wkt_field(d, 1, PROTOBUF_C_TYPE_MESSAGE);
		return f != NULL && write_array(o, m, f);
	case WKT_VALUE:
		return write_value(o, m);
	case WKT_ANY:
		return write_any(o, m);
	default:
		return write_object(o, m, NULL);
	}
}

protobuf_c_boolean
protobuf_c_json_write(const ProtobufCMessage *message, ProtobufCBuffer *buffer,
		      const ProtobufCJsonWriteOptions *options)
{
	ProtobufCJsonWriteOptions opt;
	Out o;
	int ok;

	if (message == NULL || buffer == NULL)
		return 0;
	memset(&opt, 0, sizeof opt);
	if (options != NULL)
		memcpy(&opt, options,
		       options->struct_size < sizeof opt ? options->struct_size : sizeof opt);
	o.buffer = buffer;
	o.flags = opt.flags;
	o.depth = 0;
	o.resolve = opt.resolve;
	o.resolve_data = opt.resolve_data;
	o.n = 0;
	ok = write_message(&o, message);
	if (ok && (opt.flags & PROTOBUF_C_JSON_WRITE_NEWLINE))
		out_put(&o, '\n');
	out_flush(&o);
	if (opt.flags & PROTOBUF_C_JSON_WRITE_SECURE)
		wipe(o.buf, sizeof o.buf);
	return ok;
}

/* ---- a buffer that wipes ---- */

static void
secure_append(ProtobufCBuffer *base, size_t len, const uint8_t *data)
{
	ProtobufCSecureBuffer *b = (ProtobufCSecureBuffer *) base;
	ProtobufCAllocator *a = b->allocator != NULL ? b->allocator : &sys_allocator;

	if (b->failed || len == 0)
		return;
	if (b->len + len > b->alloced) {
		size_t cap = b->alloced != 0 ? b->alloced : 256;
		uint8_t *nd;

		while (cap < b->len + len)
			cap *= 2;
		nd = a->alloc(a->allocator_data, cap);
		if (nd == NULL) {
			b->failed = 1;
			return;
		}
		if (b->len > 0)
			memcpy(nd, b->data, b->len);
		if (b->data != NULL) {
			wipe(b->data, b->alloced);
			a->free(a->allocator_data, b->data);
		}
		b->data = nd;
		b->alloced = cap;
	}
	memcpy(b->data + b->len, data, len);
	b->len += len;
}

void
protobuf_c_secure_buffer_init(ProtobufCSecureBuffer *b, ProtobufCAllocator *allocator)
{
	memset(b, 0, sizeof *b);
	b->base.append = secure_append;
	b->allocator = allocator;
}

void
protobuf_c_secure_buffer_clear(ProtobufCSecureBuffer *b)
{
	ProtobufCAllocator *a = b->allocator != NULL ? b->allocator : &sys_allocator;

	if (b->data != NULL) {
		wipe(b->data, b->alloced);
		a->free(a->allocator_data, b->data);
	}
	b->data = NULL;
	b->len = b->alloced = 0;
	b->failed = 0;
}
