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
 * The YAML printer: block style, written as the message is walked.
 *
 * It follows the protobuf JSON mapping for names and well-known types, but is
 * separate from the JSON printer. What they share are the helpers for number
 * and base64 text and the recognition of well-known types.
 */

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <inttypes.h>

#include "protobuf-c-yaml.h"
#include "protobuf-c-json-internal.h"
#include "protobuf-c-text-print-helpers.h"

#define MAX_DEPTH 500

/* A key that may be longer than 1024 characters when written (an escape is at
 * most 4 times what it stands for) is written as `? key`. */
#define MAX_SIMPLE_KEY 256

/* What the next value follows. */
typedef enum { AT_ROOT, AT_KEY, AT_DASH } Position;

/* A mapping or sequence that is being written (on the walk's stack). */
typedef struct Block {
	struct Block *parent;
	unsigned column;
	int is_seq;
	int empty;
} Block;

typedef struct {
	ProtobufCBuffer *buffer;
	ProtobufCYamlPrintOptions options;
	Block *block;			/* the innermost one that is open */
	Position at;
	unsigned depth;			/* of messages */
	size_t n;			/* bytes in buf */
	char buf[512];
} Printer;

/* ---- the text ---- */

static void
wipe(void *p, size_t n)
{
	volatile unsigned char *v = p;

	while (n-- > 0)
		*v++ = 0;
}

static void
flush(Printer *w)
{
	if (w->n > 0) {
		w->buffer->append(w->buffer, w->n, (const uint8_t *) w->buf);
		w->n = 0;
	}
}

static inline void
put(Printer *w, char c)
{
	if (w->n == sizeof w->buf)
		flush(w);
	w->buf[w->n++] = c;
}

static void
write_text(Printer *w, const char *s, size_t n)
{
	while (n > 0) {
		size_t room = sizeof w->buf - w->n, take;

		if (room == 0) {
			flush(w);
			room = sizeof w->buf;
		}
		take = n < room ? n : room;
		memcpy(w->buf + w->n, s, take);
		w->n += take;
		s += take;
		n -= take;
	}
}

static void
write_str(Printer *w, const char *s)
{
	write_text(w, s, strlen(s));
}

/* ---- the layout ---- */

static void
indent(Printer *w, unsigned column)
{
	while (column-- > 0)
		put(w, ' ');
}

static void
block_begin(Printer *w, Block *b, int is_seq)
{
	b->parent = w->block;
	b->is_seq = is_seq;
	b->empty = 1;
	b->column = 0;
	if (b->parent != NULL) {
		b->column = b->parent->column;
		/* a sequence that is the value of a key is not indented */
		if (!(is_seq && w->at == AT_KEY))
			b->column += 2;
	}
	w->block = b;
}

/* Start of a member or element of the innermost block. */
static void
block_item(Printer *w)
{
	Block *b = w->block;

	if (b->empty && w->at == AT_KEY)
		put(w, '\n');
	/* the first item of a block that follows a `- ` is on its line */
	if (!b->empty || w->at == AT_KEY)
		indent(w, b->column);
	b->empty = 0;
	if (b->is_seq) {
		write_text(w, "- ", 2);
		w->at = AT_DASH;
	}
}

static void
block_end(Printer *w)
{
	Block *b = w->block;

	if (b->empty) {
		if (w->at == AT_KEY)
			put(w, ' ');
		write_str(w, b->is_seq ? "[]\n" : "{}\n");
	}
	w->block = b->parent;
}

static void
value_begin(Printer *w)
{
	if (w->at == AT_KEY)
		put(w, ' ');
}

static void
value_end(Printer *w)
{
	put(w, '\n');
}

/* A value that is written as it is: a number, true, false, null. */
static void
write_bare(Printer *w, const char *s)
{
	value_begin(w);
	write_str(w, s);
	value_end(w);
}

/* ---- strings ---- */

/* The character at s (valid UTF-8): its code point, and *len bytes. */
static unsigned long
decode_utf8(const char *s, size_t *len)
{
	const unsigned char *p = (const unsigned char *) s;
	unsigned n = p[0] >= 0xf0 ? 4 : p[0] >= 0xe0 ? 3 : p[0] >= 0xc0 ? 2 : 1, k;
	unsigned long c = n == 1 ? p[0] : p[0] & (0x7fu >> n);

	for (k = 1; k < n; k++)
		c = (c << 6) | (p[k] & 0x3f);
	*len = n;
	return c;
}

/* May the character be in a YAML scalar as it is? */
static int
printable(unsigned long c)
{
	return (c >= 0x20 && c < 0x7f) ||
	       (c >= 0xa0 && c != 0x2028 && c != 0x2029 && c != 0xfeff &&
		c != 0xfffe && c != 0xffff);
}

/* A word that some parser reads as a boolean or null, in any case. */
static int
reserved_word(const char *s, size_t n)
{
	static const char *const words[] = {
		"null", "true", "false", "yes", "no", "on", "off", "y", "n"
	};
	size_t i, k;

	for (i = 0; i < sizeof words / sizeof words[0]; i++) {
		for (k = 0; k < n && words[i][k] != '\0' && (s[k] | 0x20) == words[i][k]; k++)
			;
		if (k == n && words[i][k] == '\0')
			return 1;
	}
	return 0;
}

/* Can the string be written without quotes? It must begin with a letter, `_`,
 * `/` or a non-ASCII character: that leaves out every indicator of YAML, and
 * everything that could be a number or a date. */
static int
is_plain(const char *s, size_t n, int ascii)
{
	size_t i, len;
	unsigned char first;

	if (n == 0 || s[n - 1] == ' ' || s[n - 1] == ':')
		return 0;
	first = (unsigned char) s[0];
	if (!(((first | 0x20) >= 'a' && (first | 0x20) <= 'z') || first == '_' ||
	      first == '/' || first >= 0x80))
		return 0;
	for (i = 0; i < n; i += len) {
		unsigned long c = decode_utf8(s + i, &len);

		if (!printable(c) || (c >= 0x80 && ascii))
			return 0;
		if ((c == ':' && i + 1 < n && s[i + 1] == ' ') ||
		    (c == ' ' && i + 1 < n && s[i + 1] == '#'))
			return 0;
	}
	return !reserved_word(s, n);
}

static void
write_hex(Printer *o, char letter, unsigned long c, int digits)
{
	static const char hex[] = "0123456789abcdef";

	put(o, '\\');
	put(o, letter);
	while (digits-- > 0)
		put(o, hex[(c >> (4 * digits)) & 15]);
}

static void
write_double_quoted(Printer *o, const char *s, size_t n, int ascii)
{
	size_t i, len;

	put(o, '"');
	for (i = 0; i < n; i += len) {
		unsigned long c = decode_utf8(s + i, &len);

		switch (c) {
		case '"': write_text(o, "\\\"", 2); break;
		case '\\': write_text(o, "\\\\", 2); break;
		case '\n': write_text(o, "\\n", 2); break;
		case '\r': write_text(o, "\\r", 2); break;
		case '\t': write_text(o, "\\t", 2); break;
		case '\b': write_text(o, "\\b", 2); break;
		case '\f': write_text(o, "\\f", 2); break;
		default:
			if (printable(c) && !(c >= 0x80 && ascii))
				write_text(o, s + i, len);
			else if (c < 0x100)
				write_hex(o, 'x', c, 2);
			else if (c < 0x10000)
				write_hex(o, 'u', c, 4);
			else
				write_hex(o, 'U', c, 8);
		}
	}
	put(o, '"');
}

/* A string, which is valid UTF-8, as a scalar. */
static void
write_scalar(Printer *w, const char *s, size_t n)
{
	int ascii = (w->options.flags & PROTOBUF_C_YAML_PRINT_ASCII) != 0;

	if (is_plain(s, n, ascii))
		write_text(w, s, n);
	else
		write_double_quoted(w, s, n, ascii);
}

static int
write_string(Printer *w, const char *s, size_t n)
{
	if (!protobuf_c_validate_utf8_strict(n, s))
		return 0;
	value_begin(w);
	write_scalar(w, s, n);
	value_end(w);
	return 1;
}

/* The end of a key that was `long_key`, or not: its colon. */
static void
key_end(Printer *w, int long_key)
{
	if (long_key) {
		put(w, '\n');
		indent(w, w->block->column);
	}
	put(w, ':');
	w->at = AT_KEY;
}

/* A new member of the innermost block, with a string for its key. */
static int
write_key(Printer *w, const char *s, size_t n)
{
	int long_key = n > MAX_SIMPLE_KEY;

	if (!protobuf_c_validate_utf8_strict(n, s))
		return 0;
	block_item(w);
	if (long_key)
		write_text(w, "? ", 2);
	write_scalar(w, s, n);
	key_end(w, long_key);
	return 1;
}

static void
write_base64(Printer *w, const uint8_t *p, size_t n)
{
	char t[PROTOBUF_C_TEXT_BASE64_SIZE(384)];
	int quoted = -1;

	value_begin(w);
	if (n == 0)
		write_text(w, "\"\"", 2);
	while (n > 0) {		/* in pieces of a multiple of 3, so only the last pads */
		size_t take = n < 384 ? n : 384;
		size_t len = protobuf_c_text_print_base64(t, p, take);

		/* the first piece tells: how it begins, and whether it is all
		 * of it and a reserved word */
		if (quoted < 0) {
			quoted = !is_plain(t, len, 0);
			if (quoted)
				put(w, '"');
		}
		write_text(w, t, len);
		p += take;
		n -= take;
	}
	if (quoted > 0)
		put(w, '"');
	value_end(w);
	if (w->options.flags & PROTOBUF_C_YAML_PRINT_SECURE)
		wipe(t, sizeof t);
}

/* ---- numbers ---- */

static void
write_signed(Printer *w, int64_t v)
{
	char t[PROTOBUF_C_TEXT_INT_SIZE];

	value_begin(w);
	write_text(w, t, protobuf_c_text_print_int64(t, v));
	value_end(w);
	if (w->options.flags & PROTOBUF_C_YAML_PRINT_SECURE)
		wipe(t, sizeof t);
}

static void
write_unsigned(Printer *w, uint64_t v)
{
	char t[PROTOBUF_C_TEXT_INT_SIZE];

	value_begin(w);
	write_text(w, t, protobuf_c_text_print_uint64(t, v));
	value_end(w);
	if (w->options.flags & PROTOBUF_C_YAML_PRINT_SECURE)
		wipe(t, sizeof t);
}

static void
write_floating(Printer *w, double d, int is_float)
{
	char t[PROTOBUF_C_TEXT_FLOAT_SIZE];
	const char *e = NULL;
	size_t n;

	if (isnan(d)) {
		write_bare(w, ".nan");
		return;
	}
	if (isinf(d)) {
		write_bare(w, d < 0 ? "-.inf" : ".inf");
		return;
	}
	n = is_float ? protobuf_c_text_print_float(t, (float) d)
		     : protobuf_c_text_print_double(t, d);
	/* before YAML 1.2, 1e+100 is a string: it needs a point */
	if (w->options.version_minor < 2 && memchr(t, '.', n) == NULL)
		e = memchr(t, 'e', n);
	value_begin(w);
	if (e != NULL) {
		write_text(w, t, (size_t) (e - t));
		write_text(w, ".0", 2);
		write_text(w, e, n - (size_t) (e - t));
	} else {
		write_text(w, t, n);
	}
	value_end(w);
	if (w->options.flags & PROTOBUF_C_YAML_PRINT_SECURE)
		wipe(t, sizeof t);
}

/* ---- messages for the walk's own use ---- */

/* An allocator that zeroes what it frees. */
typedef union {
	size_t size;
	double align_d;
	void *align_p;
	uint64_t align_u;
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

static ProtobufCAllocator *
unpack_allocator(const Printer *w)
{
	return (w->options.flags & PROTOBUF_C_YAML_PRINT_SECURE) ?
		&wiping_allocator : NULL;
}

/* ---- fields ---- */

static int write_message(Printer *w, const ProtobufCMessage *m);

/* A string or message stored as a ProtobufCBinaryData (the field option
 * represented_as_binary_data). */
static int
is_bd(const ProtobufCFieldDescriptor *f)
{
	return (f->flags & PROTOBUF_C_FIELD_FLAG_REPRESENTED_AS_BINARY_DATA) != 0 &&
	       (f->type == PROTOBUF_C_TYPE_STRING || f->type == PROTOBUF_C_TYPE_MESSAGE);
}

static int
write_bd_element(Printer *w, const ProtobufCFieldDescriptor *f, const void *p)
{
	const ProtobufCBinaryData *bd = p;
	ProtobufCMessage *m;
	int ok;

	if (f->type == PROTOBUF_C_TYPE_STRING)
		return write_string(w, bd->data != NULL ? (const char *) bd->data : "",
				    bd->data != NULL ? bd->len : 0);
	if (f->descriptor == NULL)
		return 0;
	m = protobuf_c_message_unpack(f->descriptor, unpack_allocator(w), bd->len,
				      bd->data != NULL ? bd->data : (const uint8_t *) "");
	if (m == NULL)
		return 0;
	ok = write_message(w, m);
	protobuf_c_message_free_unpacked(m, unpack_allocator(w));
	return ok;
}

/* One value of field `f` at `p`. */
static int
write_element(Printer *w, const ProtobufCFieldDescriptor *f, const void *p)
{
	if (is_bd(f))
		return write_bd_element(w, f, p);
	switch (f->type) {
	case PROTOBUF_C_TYPE_INT32:
	case PROTOBUF_C_TYPE_SINT32:
	case PROTOBUF_C_TYPE_SFIXED32:
		write_signed(w, *(const int32_t *) p);
		return 1;
	case PROTOBUF_C_TYPE_UINT32:
	case PROTOBUF_C_TYPE_FIXED32:
		write_unsigned(w, *(const uint32_t *) p);
		return 1;
	case PROTOBUF_C_TYPE_INT64:
	case PROTOBUF_C_TYPE_SINT64:
	case PROTOBUF_C_TYPE_SFIXED64:
		write_signed(w, *(const int64_t *) p);
		return 1;
	case PROTOBUF_C_TYPE_UINT64:
	case PROTOBUF_C_TYPE_FIXED64:
		write_unsigned(w, *(const uint64_t *) p);
		return 1;
	case PROTOBUF_C_TYPE_FLOAT:
		write_floating(w, (double) *(const float *) p, 1);
		return 1;
	case PROTOBUF_C_TYPE_DOUBLE:
		write_floating(w, *(const double *) p, 0);
		return 1;
	case PROTOBUF_C_TYPE_BOOL:
		write_bare(w, *(const protobuf_c_boolean *) p ? "true" : "false");
		return 1;
	case PROTOBUF_C_TYPE_ENUM: {
		const ProtobufCEnumDescriptor *ed = f->descriptor;
		const ProtobufCEnumValue *ev = NULL;
		int32_t v;

		memcpy(&v, p, 4);
		if (ed != NULL && ed->name != NULL &&
		    strcmp(ed->name, "google.protobuf.NullValue") == 0) {
			write_bare(w, "null");
			return 1;
		}
		if (!(w->options.flags & PROTOBUF_C_YAML_PRINT_ENUMS_AS_NUMBERS) &&
		    ed != NULL)
			ev = protobuf_c_enum_descriptor_get_value(ed, v);
		if (ev != NULL)
			return write_string(w, ev->name, strlen(ev->name));
		write_signed(w, v);
		return 1;
	}
	case PROTOBUF_C_TYPE_STRING: {
		const char *s = *(const char *const *) p;

		return write_string(w, s != NULL ? s : "", s != NULL ? strlen(s) : 0);
	}
	case PROTOBUF_C_TYPE_BYTES: {
		const ProtobufCBinaryData *bd = p;

		write_base64(w, bd->data, bd->len);
		return 1;
	}
	case PROTOBUF_C_TYPE_MESSAGE: {
		const ProtobufCMessage *m = *(const ProtobufCMessage *const *) p;
		const ProtobufCMessageDescriptor *d = f->descriptor;
		ProtobufCMessage *empty;
		int ok;

		if (m != NULL)
			return write_message(w, m);
		/* an element that is not there: empty */
		if (d == NULL || (empty = calloc(1, d->sizeof_message)) == NULL)
			return 0;
		protobuf_c_message_init(d, empty);
		ok = write_message(w, empty);
		free(empty);
		return ok;
	}
	}
	return 0;
}

static size_t
element_size(const ProtobufCFieldDescriptor *f)
{
	if (is_bd(f))
		return sizeof(ProtobufCBinaryData);
	switch (f->type) {
	case PROTOBUF_C_TYPE_INT32: case PROTOBUF_C_TYPE_SINT32:
	case PROTOBUF_C_TYPE_SFIXED32: case PROTOBUF_C_TYPE_UINT32:
	case PROTOBUF_C_TYPE_FIXED32: case PROTOBUF_C_TYPE_FLOAT:
	case PROTOBUF_C_TYPE_ENUM:
		return 4;
	case PROTOBUF_C_TYPE_INT64: case PROTOBUF_C_TYPE_SINT64:
	case PROTOBUF_C_TYPE_SFIXED64: case PROTOBUF_C_TYPE_UINT64:
	case PROTOBUF_C_TYPE_FIXED64: case PROTOBUF_C_TYPE_DOUBLE:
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
write_sequence(Printer *w, const ProtobufCMessage *m, const ProtobufCFieldDescriptor *f)
{
	size_t n = *(const size_t *) ((const char *) m + f->quantifier_offset), i;
	const char *data = *(const char *const *) ((const char *) m + f->offset);
	size_t size = element_size(f);
	Block block;
	int ok = 1;

	block_begin(w, &block, 1);
	for (i = 0; ok && i < n; i++) {
		block_item(w);
		ok = write_element(w, f, data + i * size);
	}
	if (ok)
		block_end(w);
	return ok;
}

/* The key of a map entry: a string, or an integer or bool of field `kf`. */
static int
write_map_key(Printer *w, const ProtobufCFieldDescriptor *kf, const void *p)
{
	switch (kf->type) {
	case PROTOBUF_C_TYPE_STRING: {
		const char *s;

		if (is_bd(kf))
			return 0;
		s = *(const char *const *) p;
		return write_key(w, s != NULL ? s : "", s != NULL ? strlen(s) : 0);
	}
	case PROTOBUF_C_TYPE_BOOL:
		/* quoted: a string, as in JSON */
		return *(const protobuf_c_boolean *) p ? write_key(w, "true", 4) :
							 write_key(w, "false", 5);
	case PROTOBUF_C_TYPE_FLOAT:
	case PROTOBUF_C_TYPE_DOUBLE:
	case PROTOBUF_C_TYPE_BYTES:
	case PROTOBUF_C_TYPE_MESSAGE:
	case PROTOBUF_C_TYPE_ENUM:
		return 0;
	default:
		break;
	}
	block_item(w);
	/* the integer itself, as a value is written, but with the colon on its
	 * line instead of a newline */
	{
		char t[PROTOBUF_C_TEXT_INT_SIZE];
		size_t n;

		switch (kf->type) {
		case PROTOBUF_C_TYPE_INT32:
		case PROTOBUF_C_TYPE_SINT32:
		case PROTOBUF_C_TYPE_SFIXED32:
			n = protobuf_c_text_print_int64(t, *(const int32_t *) p);
			break;
		case PROTOBUF_C_TYPE_UINT32:
		case PROTOBUF_C_TYPE_FIXED32:
			n = protobuf_c_text_print_uint64(t, *(const uint32_t *) p);
			break;
		case PROTOBUF_C_TYPE_UINT64:
		case PROTOBUF_C_TYPE_FIXED64:
			n = protobuf_c_text_print_uint64(t, *(const uint64_t *) p);
			break;
		default:
			n = protobuf_c_text_print_int64(t, *(const int64_t *) p);
		}
		write_text(w, t, n);
	}
	key_end(w, 0);
	return 1;
}

static int
write_map(Printer *w, const ProtobufCMessage *m, const ProtobufCFieldDescriptor *f)
{
	size_t n = *(const size_t *) ((const char *) m + f->quantifier_offset), i;
	const ProtobufCMessage *const *entries =
		*(const ProtobufCMessage *const *const *) ((const char *) m + f->offset);
	const ProtobufCMessageDescriptor *ed = f->descriptor;
	const ProtobufCFieldDescriptor *kf, *vf;
	Block block;
	int ok = 1;

	if (ed == NULL ||
	    (kf = protobuf_c_message_descriptor_get_field(ed, 1)) == NULL ||
	    (vf = protobuf_c_message_descriptor_get_field(ed, 2)) == NULL)
		return 0;
	block_begin(w, &block, 0);
	for (i = 0; ok && i < n; i++)
		ok = write_map_key(w, kf, (const char *) entries[i] + kf->offset) &&
		     write_element(w, vf, (const char *) entries[i] + vf->offset);
	if (ok)
		block_end(w);
	return ok;
}

/* Is a field without presence zero or empty? */
static int
is_zero(const ProtobufCFieldDescriptor *f, const void *p)
{
	if (is_bd(f)) {
		const ProtobufCBinaryData *bd = p;

		/* a message that is there is not zero, even an empty one */
		return f->type == PROTOBUF_C_TYPE_MESSAGE
		       ? bd->data == NULL && bd->len == 0 : bd->len == 0;
	}
	switch (f->type) {
	case PROTOBUF_C_TYPE_BOOL:
		return *(const protobuf_c_boolean *) p == 0;
	case PROTOBUF_C_TYPE_FLOAT:
		return *(const float *) p == 0;
	case PROTOBUF_C_TYPE_DOUBLE:
		return *(const double *) p == 0;
	case PROTOBUF_C_TYPE_STRING:
		return *(const char *const *) p == NULL ||
		       **(const char *const *) p == '\0';
	case PROTOBUF_C_TYPE_BYTES:
		return ((const ProtobufCBinaryData *) p)->len == 0;
	case PROTOBUF_C_TYPE_MESSAGE:
		return *(const void *const *) p == NULL;
	default:
		return element_size(f) == 8 ? *(const uint64_t *) p == 0 :
					      *(const uint32_t *) p == 0;
	}
}

/* The same decisions as protobuf_c_message_pack(). */
static int
field_is_written(const Printer *w, const ProtobufCMessage *m,
		 const ProtobufCFieldDescriptor *f)
{
	const char *member = (const char *) m + f->offset;
	const char *q = (const char *) m + f->quantifier_offset;
	int emit_defaults = (w->options.flags & PROTOBUF_C_YAML_PRINT_EMIT_DEFAULTS) != 0;
	int ptr_type = !is_bd(f) && (f->type == PROTOBUF_C_TYPE_MESSAGE ||
				     f->type == PROTOBUF_C_TYPE_STRING);

	if (f->label == PROTOBUF_C_LABEL_REQUIRED)
		return 1;
	if (f->label == PROTOBUF_C_LABEL_REPEATED)
		return *(const size_t *) q > 0 || emit_defaults;
	if ((f->flags & PROTOBUF_C_FIELD_FLAG_ONEOF) &&
	    *(const uint32_t *) q != f->id)
		return 0;
	if ((f->flags & PROTOBUF_C_FIELD_FLAG_ONEOF) ||
	    f->label == PROTOBUF_C_LABEL_OPTIONAL) {
		if (ptr_type) {
			const void *ptr = *(const void *const *) member;

			/* a selected oneof member is written, even at its
			 * default */
			return ptr != NULL &&
			       ((f->flags & PROTOBUF_C_FIELD_FLAG_ONEOF) ||
				ptr != f->default_value);
		}
		return (f->flags & PROTOBUF_C_FIELD_FLAG_ONEOF) ||
		       *(const protobuf_c_boolean *) q != 0;
	}
	/* no label: proto3 */
	return !is_zero(f, member) ||
	       (emit_defaults && f->type != PROTOBUF_C_TYPE_MESSAGE);
}

/* The key of a field. */
static int
write_name(Printer *w, const ProtobufCFieldDescriptor *f)
{
	const char *n = f->name;
	char *camel, *c;
	int up = 0, ok;

	if (w->options.flags & PROTOBUF_C_YAML_PRINT_PROTO_NAMES)
		return write_key(w, n, strlen(n));
	if (f->json_name != NULL)
		return write_key(w, f->json_name, strlen(f->json_name));
	/* older generated code: lowerCamelCase, as protoc derives it */
	camel = c = malloc(strlen(n) + 1);
	if (camel == NULL)
		return 0;
	for (; *n != '\0'; n++) {
		if (*n == '_') {
			up = 1;
			continue;
		}
		*c++ = up && *n >= 'a' && *n <= 'z' ? (char) (*n - 'a' + 'A') : *n;
		up = 0;
	}
	ok = write_key(w, camel, (size_t) (c - camel));
	free(camel);
	return ok;
}

static int
write_type_url(Printer *w, const char *type_url)
{
	return write_key(w, "@type", 5) &&
	       write_string(w, type_url, strlen(type_url));
}

/* A mapping of the fields of `m`, preceded by "@type" if `type_url`. */
static int
write_object(Printer *w, const ProtobufCMessage *m, const char *type_url)
{
	const ProtobufCMessageDescriptor *d = m->descriptor;
	Block block;
	unsigned i;
	int ok = 1;

	if (d->n_fields > 0 && d->fields[0].name == NULL)
		return 0;
	block_begin(w, &block, 0);
	if (type_url != NULL)
		ok = write_type_url(w, type_url);
	for (i = 0; ok && i < d->n_fields; i++) {
		const ProtobufCFieldDescriptor *f = d->fields + i;

		if (!field_is_written(w, m, f))
			continue;
		ok = write_name(w, f);
		if (!ok)
			break;
		if (f->label != PROTOBUF_C_LABEL_REPEATED)
			ok = write_element(w, f, (const char *) m + f->offset);
		else if (f->flags & PROTOBUF_C_FIELD_FLAG_MAP)
			ok = write_map(w, m, f);
		else
			ok = write_sequence(w, m, f);
	}
	if (ok)
		block_end(w);
	return ok;
}

/* ---- well-known types ---- */

/* ".5", ".000001", or nothing; returns its length */
static int
format_fraction(char *t, size_t size, int32_t nanos)
{
	if (nanos == 0)
		return 0;
	if (nanos % 1000000 == 0)
		return snprintf(t, size, ".%03d", (int) (nanos / 1000000));
	if (nanos % 1000 == 0)
		return snprintf(t, size, ".%06d", (int) (nanos / 1000));
	return snprintf(t, size, ".%09d", (int) nanos);
}

/* The seconds and nanos of a Timestamp or Duration. */
static int
get_time(const ProtobufCMessage *m, int64_t *secs, int32_t *nanos)
{
	const ProtobufCFieldDescriptor *sf =
		json_wkt_field(m->descriptor, 1, PROTOBUF_C_TYPE_INT64);
	const ProtobufCFieldDescriptor *nf =
		json_wkt_field(m->descriptor, 2, PROTOBUF_C_TYPE_INT32);

	if (sf == NULL || nf == NULL)
		return 0;
	memcpy(secs, (const char *) m + sf->offset, 8);
	memcpy(nanos, (const char *) m + nf->offset, 4);
	return 1;
}

static int
write_timestamp(Printer *w, const ProtobufCMessage *m)
{
	int64_t secs, days, y;
	int32_t nanos;
	unsigned mo, da;
	char t[64];
	int n;

	if (!get_time(m, &secs, &nanos) ||
	    secs < JSON_MIN_TIMESTAMP_SECONDS || secs > JSON_MAX_TIMESTAMP_SECONDS ||
	    nanos < 0 || nanos > 999999999)
		return 0;
	days = secs / 86400;
	secs %= 86400;
	if (secs < 0) {
		secs += 86400;
		days--;
	}
	json_civil_from_days(days, &y, &mo, &da);
	n = snprintf(t, sizeof t, "%04d-%02u-%02uT%02d:%02d:%02d", (int) y, mo, da,
		     (int) (secs / 3600), (int) (secs / 60 % 60), (int) (secs % 60));
	n += format_fraction(t + n, sizeof t - (size_t) n, nanos);
	t[n++] = 'Z';
	return write_string(w, t, (size_t) n);
}

static int
write_duration(Printer *w, const ProtobufCMessage *m)
{
	int64_t secs;
	int32_t nanos;
	char t[48];
	int n;

	if (!get_time(m, &secs, &nanos) ||
	    secs < -JSON_MAX_DURATION_SECONDS || secs > JSON_MAX_DURATION_SECONDS ||
	    nanos < -999999999 || nanos > 999999999 ||
	    (secs > 0 && nanos < 0) || (secs < 0 && nanos > 0))
		return 0;
	n = snprintf(t, sizeof t, "%s%" PRId64, secs < 0 || nanos < 0 ? "-" : "",
		     secs < 0 ? -secs : secs);
	n += format_fraction(t + n, sizeof t - (size_t) n, nanos < 0 ? -nanos : nanos);
	t[n++] = 's';
	return write_string(w, t, (size_t) n);
}

static int
write_field_mask(Printer *w, const ProtobufCMessage *m)
{
	const ProtobufCFieldDescriptor *pf =
		json_wkt_field(m->descriptor, 1, PROTOBUF_C_TYPE_STRING);
	size_t n, i, size = 1;
	char *const *paths;
	char *text, *out;
	int ok = 1;

	if (pf == NULL || pf->label != PROTOBUF_C_LABEL_REPEATED)
		return 0;
	n = *(const size_t *) ((const char *) m + pf->quantifier_offset);
	paths = *(char *const *const *) ((const char *) m + pf->offset);
	for (i = 0; i < n; i++)
		size += strlen(paths[i]) + 1;
	text = out = malloc(size);
	if (text == NULL)
		return 0;
	for (i = 0; ok && i < n; i++) {
		const char *c;

		if (i > 0)
			*out++ = ',';
		for (c = paths[i]; ok && *c != '\0'; c++) {
			if (*c == '_') {		/* snake_case to camelCase */
				ok = c[1] >= 'a' && c[1] <= 'z';
				if (ok)
					*out++ = (char) (*++c - 'a' + 'A');
			} else if ((*c >= 'A' && *c <= 'Z') || *c == '"' ||
				   *c == '\\' || (unsigned char) *c < 0x20 ||
				   (unsigned char) *c >= 0x80) {
				ok = 0;		/* does not come back the same */
			} else {
				*out++ = *c;
			}
		}
	}
	ok = ok && write_string(w, text, (size_t) (out - text));
	if (w->options.flags & PROTOBUF_C_YAML_PRINT_SECURE)
		wipe(text, size);
	free(text);
	return ok;
}

static int
write_value(Printer *w, const ProtobufCMessage *m)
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
		return 0;
	kase = *(const uint32_t *) ((const char *) m + nullf->quantifier_offset);
	switch (kase) {
	case 2: {
		double v;

		memcpy(&v, (const char *) m + numf->offset, 8);
		if (isnan(v) || isinf(v))	/* a Value has no such number */
			return 0;
		write_floating(w, v, 0);
		return 1;
	}
	case 3:
		return write_element(w, strf, (const char *) m + strf->offset);
	case 4:
		return write_element(w, boolf, (const char *) m + boolf->offset);
	case 5:
	case 6: {
		const ProtobufCFieldDescriptor *f = kase == 5 ? structf : listf;

		return write_element(w, f, (const char *) m + f->offset);
	}
	default:				/* 1, or not set */
		write_bare(w, "null");
		return 1;
	}
}

static int
write_any(Printer *w, const ProtobufCMessage *m)
{
	const ProtobufCMessageDescriptor *d = m->descriptor;
	const ProtobufCFieldDescriptor *uf = json_wkt_field(d, 1, PROTOBUF_C_TYPE_STRING);
	const ProtobufCFieldDescriptor *vf = json_wkt_field(d, 2, PROTOBUF_C_TYPE_BYTES);
	const ProtobufCMessageDescriptor *ed;
	const ProtobufCBinaryData *bd;
	const char *url, *slash;
	ProtobufCMessage *inner;
	JsonWkt kind;
	Block block;
	int ok;

	if (uf == NULL || vf == NULL)
		return 0;
	url = *(const char *const *) ((const char *) m + uf->offset);
	bd = (const ProtobufCBinaryData *) ((const char *) m + vf->offset);
	if ((url == NULL || url[0] == '\0') && bd->len == 0) {
		block_begin(w, &block, 0);
		block_end(w);
		return 1;
	}
	slash = url != NULL ? strrchr(url, '/') : NULL;
	if (slash == NULL || slash[1] == '\0' || w->options.resolve == NULL)
		return 0;
	ed = w->options.resolve(w->options.resolve_data, slash + 1);
	if (ed == NULL)
		return 0;
	inner = protobuf_c_message_unpack(ed, unpack_allocator(w), bd->len, bd->data);
	if (inner == NULL)
		return 0;
	kind = json_wkt_kind(ed);
	if (kind == WKT_NONE || kind == WKT_EMPTY) {
		ok = write_object(w, inner, url);
	} else {
		block_begin(w, &block, 0);
		ok = write_type_url(w, url) && write_key(w, "value", 5) &&
		     write_message(w, inner);
		if (ok)
			block_end(w);
	}
	protobuf_c_message_free_unpacked(inner, unpack_allocator(w));
	return ok;
}

static int
write_message_inner(Printer *w, const ProtobufCMessage *m)
{
	const ProtobufCMessageDescriptor *d = m->descriptor;
	const ProtobufCFieldDescriptor *f;

	switch (json_wkt_kind(d)) {
	case WKT_TIMESTAMP:
		return write_timestamp(w, m);
	case WKT_DURATION:
		return write_duration(w, m);
	case WKT_FIELD_MASK:
		return write_field_mask(w, m);
	case WKT_WRAPPER:
		f = protobuf_c_message_descriptor_get_field(d, 1);
		if (f == NULL || f->label == PROTOBUF_C_LABEL_REPEATED ||
		    f->type == PROTOBUF_C_TYPE_MESSAGE)
			return 0;
		return write_element(w, f, (const char *) m + f->offset);
	case WKT_STRUCT:
		f = json_wkt_field(d, 1, PROTOBUF_C_TYPE_MESSAGE);
		return f != NULL && write_map(w, m, f);
	case WKT_LIST_VALUE:
		f = json_wkt_field(d, 1, PROTOBUF_C_TYPE_MESSAGE);
		return f != NULL && write_sequence(w, m, f);
	case WKT_VALUE:
		return write_value(w, m);
	case WKT_ANY:
		return write_any(w, m);
	default:
		return write_object(w, m, NULL);
	}
}

static int
write_message(Printer *w, const ProtobufCMessage *m)
{
	int ok;

	if (m->descriptor == NULL || w->depth >= MAX_DEPTH)
		return 0;
	w->depth++;
	ok = write_message_inner(w, m);
	w->depth--;
	return ok;
}

protobuf_c_boolean
protobuf_c_yaml_print(const ProtobufCMessage *message, ProtobufCBuffer *buffer,
		      const ProtobufCYamlPrintOptions *options)
{
	ProtobufCYamlPrintOptions defaults = PROTOBUF_C_YAML_PRINT_OPTIONS_INIT;
	Printer w;
	int ok;

	if (message == NULL || buffer == NULL)
		return 0;
	memset(&w, 0, sizeof w);
	w.buffer = buffer;
	w.options = defaults;
	if (options != NULL)
		memcpy(&w.options, options, options->struct_size < sizeof w.options ?
		       options->struct_size : sizeof w.options);
	if (w.options.version_major != 1 || w.options.version_minor > 2)
		return 0;
	w.at = AT_ROOT;

	if (w.options.flags & PROTOBUF_C_YAML_PRINT_DOCUMENT_START)
		write_str(&w, "---\n");
	ok = write_message(&w, message);
	flush(&w);
	if (w.options.flags & PROTOBUF_C_YAML_PRINT_SECURE)
		wipe(w.buf, sizeof w.buf);
	return ok;
}
