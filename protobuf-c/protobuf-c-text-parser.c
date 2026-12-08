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
 * The text format parser. The text is collected until protobuf_c_text_parser_
 * finish(), then read by a recursive descent parser straight into a message
 * built from the descriptors, in an arena that is emptied (and wiped, for a
 * secure parser) after the callback. Errors longjmp out of the parser.
 */

#include <ctype.h>
#include <float.h>
#include <locale.h>
#include <math.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "protobuf-c-text.h"
#include "protobuf-c-text-parse-helpers.h"

#define DEFAULT_MAX_DEPTH 100
#define DEFAULT_MAX_SIZE ((size_t) 64 << 20)
#define FIRST_CHUNK_SIZE ((size_t) 8 << 10)
#define MAX_CHUNK_SIZE ((size_t) 1 << 20)
#define CHUNK_HEADER 32

/* ------------------------------------------------------------------ */
/* memory */

typedef struct Chunk Chunk;
struct Chunk {
	Chunk *next;
	size_t cap, used;
};

struct ProtobufCTextParser {
	const ProtobufCMessageDescriptor *desc;
	ProtobufCTextMessageFn on_message;
	void *user_data;
	unsigned flags;
	unsigned max_depth;
	size_t max_size;
	ProtobufCAllocator *alloc;
	int secure;
	ProtobufCJsonResolveFn resolve;
	void *resolve_data;
	ProtobufCTextError error;
	int finished;

	char *buf;
	size_t len, cap;

	Chunk *cur, *keep;
	size_t next_chunk;
};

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
	volatile unsigned char *v = p;

	while (n-- > 0)
		*v++ = 0;
#if defined(__GNUC__)
	__asm__ __volatile__("" : : "r"(p) : "memory");
#endif
}

static void
rd_free(ProtobufCTextParser *r, void *p, size_t size)
{
	if (p == NULL)
		return;
	if (r->secure)
		wipe(p, size);
	r->alloc->free(r->alloc->allocator_data, p);
}

static void *
arena_alloc(ProtobufCTextParser *r, size_t n)
{
	Chunk *c = r->cur;
	void *p;

	n = (n + 15) & ~(size_t) 15;
	if (n == 0)
		n = 16;
	if (c == NULL || c->cap - c->used < n) {
		size_t cap = r->next_chunk;
		Chunk *nc;

		if (n > cap)
			cap = n;
		nc = r->alloc->alloc(r->alloc->allocator_data, CHUNK_HEADER + cap);
		if (nc == NULL)
			return NULL;
		nc->next = c;
		nc->cap = cap;
		nc->used = 0;
		if (r->keep == NULL)
			r->keep = nc;
		r->cur = c = nc;
		if (r->next_chunk < MAX_CHUNK_SIZE)
			r->next_chunk *= 2;
	}
	p = (char *) c + CHUNK_HEADER + c->used;
	c->used += n;
	memset(p, 0, n);
	return p;
}

static void
arena_reset(ProtobufCTextParser *r)
{
	Chunk *c = r->cur;

	while (c != NULL) {
		Chunk *next = c->next;

		if (c == r->keep) {
			if (r->secure)
				wipe((char *) c + CHUNK_HEADER, c->used);
			c->used = 0;
			c->next = NULL;
		} else {
			rd_free(r, c, CHUNK_HEADER + c->cap);
		}
		c = next;
	}
	r->cur = r->keep;
	r->next_chunk = FIRST_CHUNK_SIZE * 2;
}

/* ------------------------------------------------------------------ */
/* the parser's state, errors, tokens */

typedef enum { T_EOF, T_IDENT, T_INT, T_FLOAT, T_STRING, T_SYM } TokKind;

typedef struct {
	TokKind kind;
	size_t off;
	const char *text;
	size_t len;
	char sym;
	uint64_t ival;
	int base;		/* of an integer: 8, 10 or 16 */
	double fval;
	char *sval;		/* a string, decoded, NUL terminated */
	size_t slen;
} Tok;

typedef struct {
	ProtobufCTextParser *r;
	const char *base, *p, *end;
	unsigned depth;
	Tok la;
	int have_la;
	jmp_buf jb;
} Parse;

#if defined(__GNUC__)
# define NORETURN __attribute__((noreturn))
#else
# define NORETURN
#endif

static void NORETURN
fail(Parse *P, ProtobufCTextErrorCode code, size_t off, const char *fmt, ...)
{
	ProtobufCTextParser *r = P->r;
	uint64_t line = 1, column = 1;
	size_t i;
	va_list ap;

	for (i = 0; i < off && i < (size_t) (P->end - P->base); i++) {
		if (P->base[i] == '\n') {
			line++;
			column = 1;
		} else {
			column++;
		}
	}
	if (r->error.code == PROTOBUF_C_TEXT_ERROR_NONE) {
		r->error.code = code;
		r->error.offset = off;
		r->error.line = line;
		r->error.column = column;
		va_start(ap, fmt);
		vsnprintf(r->error.message, sizeof r->error.message, fmt, ap);
		va_end(ap);
	}
	longjmp(P->jb, 1);
}

static void *
pnew(Parse *P, size_t n)
{
	void *p = arena_alloc(P->r, n);

	if (p == NULL)
		fail(P, PROTOBUF_C_TEXT_ERROR_NOMEM, (size_t) (P->p - P->base), "out of memory");
	return p;
}

/* A name from the text, made safe to put in a message. */
static const char *
printable(const char *s, size_t n, char out[56])
{
	size_t i;

	if (n > 48)
		n = 48;
	for (i = 0; i < n; i++)
		out[i] = (s[i] >= 0x20 && s[i] < 0x7f) ? s[i] : '?';
	out[n] = '\0';
	return out;
}

/* ------------------------------------------------------------------ */
/* the lexer */

static int
is_alpha(int c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static int
is_digit(int c)
{
	return c >= '0' && c <= '9';
}

static int
hexval(int c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

static int
peekc(const Parse *P, size_t k)
{
	return P->p + k < P->end ? (unsigned char) P->p[k] : -1;
}

static void
skip_space(Parse *P)
{
	const char *p = P->p, *end = P->end;

	while (p < end) {
		char c = *p;

		if (c == ' ' || c == '\n' || c == '\t' || c == '\r' || c == '\v' || c == '\f') {
			p++;
		} else if (c == '#') {
			while (p < end && *p != '\n')
				p++;
		} else {
			break;
		}
	}
	P->p = p;
}

/* Skip the decimal digits at P->p; the value of the first 19 (all of them,
 * if there are no more) is added to *v, which is the number so far. */
static void
skip_digits(Parse *P, uint64_t *v)
{
	const char *p = P->p, *end = P->end;
	uint64_t x = v != NULL ? *v : 0;

	while (p < end && (unsigned) (unsigned char) *p - '0' <= 9) {
		x = x * 10 + (unsigned) (*p - '0');
		p++;
	}
	if (v != NULL)
		*v = x;
	P->p = p;
}

static size_t
put_utf8(char *out, uint32_t cp)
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

/* The decoded bytes of a string, growing in the arena. */
typedef struct {
	char *p;
	size_t n, cap;
} SBuf;

static void
sb_room(Parse *P, SBuf *sb, size_t more)
{
	if (sb->n + more + 1 > sb->cap) {
		size_t cap = sb->cap ? sb->cap * 2 : 64;
		char *np;

		while (cap < sb->n + more + 1)
			cap *= 2;
		np = pnew(P, cap);
		if (sb->n > 0)
			memcpy(np, sb->p, sb->n);
		sb->p = np;
		sb->cap = cap;
	}
}

static void
sb_put(Parse *P, SBuf *sb, char c)
{
	sb_room(P, sb, 1);
	sb->p[sb->n++] = c;
}

/* One quoted piece, at its opening quote; the decoded bytes are added to `sb`. */
static void
lex_quoted(Parse *P, SBuf *sb)
{
	int quote = peekc(P, 0);
	size_t start = (size_t) (P->p - P->base);

	P->p++;
	for (;;) {
		int c = peekc(P, 0);
		size_t epos = (size_t) (P->p - P->base);

		if (c == -1 || c == '\n')
			fail(P, PROTOBUF_C_TEXT_ERROR_SYNTAX, start, "unterminated string");
		P->p++;
		if (c == quote)
			return;
		if (c != '\\') {
			sb_put(P, sb, (char) c);
			continue;
		}
		c = peekc(P, 0);
		P->p++;
		switch (c) {
		case 'a': sb_put(P, sb, '\a'); break;
		case 'b': sb_put(P, sb, '\b'); break;
		case 'f': sb_put(P, sb, '\f'); break;
		case 'n': sb_put(P, sb, '\n'); break;
		case 'r': sb_put(P, sb, '\r'); break;
		case 't': sb_put(P, sb, '\t'); break;
		case 'v': sb_put(P, sb, '\v'); break;
		case '?': case '\\': case '\'': case '"': sb_put(P, sb, (char) c); break;
		case 'x': case 'X': {
			int v = 0, k;

			if (hexval(peekc(P, 0)) < 0)
				fail(P, PROTOBUF_C_TEXT_ERROR_SYNTAX, epos,
				     "\\x needs hexadecimal digits");
			for (k = 0; k < 2 && hexval(peekc(P, 0)) >= 0; k++) {
				v = v * 16 + hexval(peekc(P, 0));
				P->p++;
			}
			sb_put(P, sb, (char) v);
			break;
		}
		case 'u': case 'U': {
			int digits = c == 'u' ? 4 : 8, k;
			uint32_t cp = 0;

			for (k = 0; k < digits; k++) {
				if (hexval(peekc(P, 0)) < 0)
					fail(P, PROTOBUF_C_TEXT_ERROR_SYNTAX, epos,
					     "bad unicode escape");
				cp = cp * 16 + (uint32_t) hexval(peekc(P, 0));
				P->p++;
			}
			if (cp > 0x10FFFF || (cp >= 0xD800 && cp < 0xE000))
				fail(P, PROTOBUF_C_TEXT_ERROR_SYNTAX, epos, "bad unicode escape");
			sb_room(P, sb, 4);
			sb->n += put_utf8(sb->p + sb->n, cp);
			break;
		}
		default:
			if (c >= '0' && c <= '7') {
				int v = c - '0', k;

				for (k = 0; k < 2 && peekc(P, 0) >= '0' && peekc(P, 0) <= '7'; k++) {
					v = v * 8 + (peekc(P, 0) - '0');
					P->p++;
				}
				if (v > 255)
					fail(P, PROTOBUF_C_TEXT_ERROR_SYNTAX, epos,
					     "octal escape out of range");
				sb_put(P, sb, (char) v);
			} else {
				fail(P, PROTOBUF_C_TEXT_ERROR_SYNTAX, epos, "bad escape in string");
			}
		}
	}
}

/* A string: one or more quoted pieces, with space and comments between. */
static void
lex_string(Parse *P, Tok *t)
{
	SBuf sb = { NULL, 0, 0 };

	while (peekc(P, 0) == '"' || peekc(P, 0) == '\'') {
		lex_quoted(P, &sb);
		skip_space(P);
	}
	sb_room(P, &sb, 0);
	sb.p[sb.n] = '\0';
	t->kind = T_STRING;
	t->sval = sb.p;
	t->slen = sb.n;
}

static double
text_to_double(const char *t, size_t n)
{
	char buf[128];
	const char *point;
	size_t i;
	double d;

	if (protobuf_c_text_parse_double_fast(t, n, &d))
		return d;
	point = localeconv()->decimal_point;
	if (n >= sizeof buf)
		return HUGE_VAL;
	for (i = 0; i < n; i++)
		buf[i] = (t[i] == '.' && point[0] != '\0') ? point[0] : t[i];
	buf[n] = '\0';
	return strtod(buf, NULL);
}

static void
lex_number(Parse *P, Tok *t)
{
	const char *start = P->p;
	int is_float = 0;
	size_t off = t->off;

	if (peekc(P, 0) == '0' && (peekc(P, 1) == 'x' || peekc(P, 1) == 'X')) {
		uint64_t v = 0;

		P->p += 2;
		if (hexval(peekc(P, 0)) < 0)
			fail(P, PROTOBUF_C_TEXT_ERROR_SYNTAX, off, "bad hexadecimal number");
		while (hexval(peekc(P, 0)) >= 0) {
			if (v > (UINT64_MAX >> 4))
				fail(P, PROTOBUF_C_TEXT_ERROR_RANGE, off, "number too large");
			v = v * 16 + (uint64_t) hexval(peekc(P, 0));
			P->p++;
		}
		t->kind = T_INT;
		t->ival = v;
		t->base = 16;
	} else {
		int leading_zero = peekc(P, 0) == '0' && is_digit(peekc(P, 1));
		uint64_t dec = 0;	/* the digits as a number: right if there are at most 19 */

		skip_digits(P, &dec);
		if (peekc(P, 0) == '.') {
			is_float = 1;
			P->p++;
			skip_digits(P, NULL);
		}
		if (peekc(P, 0) == 'e' || peekc(P, 0) == 'E') {
			int k = 1;

			if (peekc(P, k) == '+' || peekc(P, k) == '-')
				k++;
			if (is_digit(peekc(P, k))) {
				is_float = 1;
				P->p += k;
				skip_digits(P, NULL);
			}
		}
		if (is_float) {
			if (leading_zero)
				fail(P, PROTOBUF_C_TEXT_ERROR_SYNTAX, off,
				     "a number with a fraction or exponent cannot start with 0");
			t->kind = T_FLOAT;
			t->fval = text_to_double(start, (size_t) (P->p - start));
			if (peekc(P, 0) == 'f' || peekc(P, 0) == 'F')
				P->p++;
		} else if ((peekc(P, 0) == 'f' || peekc(P, 0) == 'F') && !leading_zero) {
			t->kind = T_FLOAT;	/* 10f */
			t->fval = text_to_double(start, (size_t) (P->p - start));
			P->p++;
		} else {
			uint64_t v = 0;
			const char *q;
			int octal = start[0] == '0' && P->p - start > 1;

			if (!octal && P->p - start <= 19) {	/* it cannot overflow */
				t->kind = T_INT;
				t->ival = dec;
				t->base = 10;
				goto done;
			}
			for (q = start; q < P->p; q++) {
				unsigned d = (unsigned) (*q - '0');

				if (octal && d > 7)
					fail(P, PROTOBUF_C_TEXT_ERROR_SYNTAX, off, "bad octal number");
				if (v > (UINT64_MAX - d) / (octal ? 8 : 10))
					fail(P, PROTOBUF_C_TEXT_ERROR_RANGE, off, "number too large");
				v = v * (octal ? 8 : 10) + d;
			}
			t->kind = T_INT;
			t->ival = v;
			t->base = octal ? 8 : 10;
		}
	}
done:
	if (is_alpha(peekc(P, 0)) || is_digit(peekc(P, 0)))
		fail(P, PROTOBUF_C_TEXT_ERROR_SYNTAX, (size_t) (P->p - P->base),
		     "a number is followed by letters");
}

static void
lex(Parse *P, Tok *t)
{
	int c;

	memset(t, 0, sizeof *t);
	skip_space(P);
	t->off = (size_t) (P->p - P->base);
	t->text = P->p;
	c = peekc(P, 0);
	if (c == -1) {
		t->kind = T_EOF;
		return;
	}
	if (is_alpha(c)) {
		const char *p = P->p + 1, *end = P->end;

		while (p < end && (is_alpha((unsigned char) *p) || is_digit((unsigned char) *p)))
			p++;
		P->p = p;
		t->kind = T_IDENT;
	} else if (is_digit(c) || (c == '.' && is_digit(peekc(P, 1)))) {
		lex_number(P, t);
	} else if (c == '"' || c == '\'') {
		lex_string(P, t);
	} else if (c < 0x20 || c >= 0x7f || strchr("{}<>[]:;,-", c) == NULL) {
		fail(P, PROTOBUF_C_TEXT_ERROR_SYNTAX, t->off, "unexpected character 0x%02x",
		     (unsigned) c);
	} else {
		P->p++;
		t->kind = T_SYM;
		t->sym = (char) c;
	}
	t->len = (size_t) (P->p - t->text);
}

static Tok *
peek(Parse *P)
{
	if (!P->have_la) {
		lex(P, &P->la);
		P->have_la = 1;
	}
	return &P->la;
}

static Tok
advance(Parse *P)
{
	Tok t = *peek(P);

	P->have_la = 0;
	return t;
}

static int
is_sym(const Tok *t, char c)
{
	return t->kind == T_SYM && t->sym == c;
}

static int
accept_sym(Parse *P, char c)
{
	if (is_sym(peek(P), c)) {
		advance(P);
		return 1;
	}
	return 0;
}

static int
ident_is(const Tok *t, const char *word)
{
	size_t n = strlen(word), i;

	if (t->kind != T_IDENT || t->len != n)
		return 0;
	for (i = 0; i < n; i++)
		if (tolower((unsigned char) t->text[i]) != word[i])
			return 0;
	return 1;
}

static void NORETURN
syntax_error(Parse *P, const Tok *t, const char *expected)
{
	char buf[56];

	if (t->kind == T_EOF)
		fail(P, PROTOBUF_C_TEXT_ERROR_SYNTAX, t->off, "expected %s, found the end of the text",
		     expected);
	if (t->kind == T_STRING)
		fail(P, PROTOBUF_C_TEXT_ERROR_SYNTAX, t->off, "expected %s, found a string", expected);
	fail(P, PROTOBUF_C_TEXT_ERROR_SYNTAX, t->off, "expected %s, found \"%s\"", expected,
	     printable(t->text, t->len, buf));
}

/* ------------------------------------------------------------------ */
/* the parser */

typedef struct {
	char *data;
	size_t n, cap, elt;
} Vec;

static void *
vec_push(Parse *P, Vec *v)
{
	if (v->n == v->cap) {
		size_t cap = v->cap ? v->cap * 2 : 8;
		char *d = pnew(P, cap * v->elt);

		if (v->n > 0)
			memcpy(d, v->data, v->n * v->elt);
		v->data = d;
		v->cap = cap;
	}
	return v->data + v->n++ * v->elt;
}

/* Is `f` a string or message that is stored as a ProtobufCBinaryData
 * (the field option represented_as_binary_data)? Its `type` is still the
 * type of the .proto field, which is what the text follows. */
static int
is_bd(const ProtobufCFieldDescriptor *f)
{
	return (f->flags & PROTOBUF_C_FIELD_FLAG_REPRESENTED_AS_BINARY_DATA) != 0 &&
	       (f->type == PROTOBUF_C_TYPE_STRING || f->type == PROTOBUF_C_TYPE_MESSAGE);
}

static size_t
element_size(ProtobufCType type)
{
	switch (type) {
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
	case PROTOBUF_C_TYPE_STRING: case PROTOBUF_C_TYPE_MESSAGE:
		return sizeof(void *);
	case PROTOBUF_C_TYPE_BYTES:
		return sizeof(ProtobufCBinaryData);
	}
	return 0;
}

static int
field_checks_utf8(const ProtobufCFieldDescriptor *f)
{
	const ProtobufCFeatures *ft = f->features;

	if (ft == NULL ||
	    ft->struct_size < offsetof(ProtobufCFeatures, utf8_validation) + 1)
		return 1;
	return ft->utf8_validation != PROTOBUF_C_UTF8_VALIDATION_NONE;
}

static int
enum_is_closed(const ProtobufCEnumDescriptor *e)
{
	const ProtobufCFeatures *ft = e->features;

	return ft != NULL &&
	       ft->struct_size >= offsetof(ProtobufCFeatures, enum_type) + 1 &&
	       ft->enum_type == PROTOBUF_C_ENUM_TYPE_CLOSED;
}

static void
mark_present(ProtobufCMessage *msg, const ProtobufCFieldDescriptor *f)
{
	if (f->label == PROTOBUF_C_LABEL_OPTIONAL &&
	    !(f->flags & PROTOBUF_C_FIELD_FLAG_ONEOF) && f->quantifier_offset != 0)
		*(protobuf_c_boolean *) ((char *) msg + f->quantifier_offset) = 1;
}

static const ProtobufCFieldDescriptor *
field_by_id(const ProtobufCMessageDescriptor *d, uint32_t id, ProtobufCType type)
{
	unsigned i;

	for (i = 0; i < d->n_fields; i++)
		if (d->fields[i].id == id)
			return d->fields[i].type == type ? d->fields + i : NULL;
	return NULL;
}

static const ProtobufCFieldDescriptor *
find_field(const ProtobufCMessageDescriptor *d, const char *name, size_t n)
{
	unsigned i;

	if (memchr(name, '\0', n) != NULL)
		return NULL;
	if (d->fields_sorted_by_name != NULL) {
		unsigned lo = 0, hi = d->n_fields;

		while (lo < hi) {
			unsigned mid = lo + (hi - lo) / 2;
			const ProtobufCFieldDescriptor *f = d->fields + d->fields_sorted_by_name[mid];
			int c = strncmp(f->name, name, n);

			if (c == 0 && f->name[n] != '\0')
				c = 1;
			if (c == 0)
				return f;
			if (c < 0)
				lo = mid + 1;
			else
				hi = mid;
		}
		return NULL;
	}
	for (i = 0; i < d->n_fields; i++)
		if (strncmp(d->fields[i].name, name, n) == 0 && d->fields[i].name[n] == '\0')
			return d->fields + i;
	return NULL;
}

static ProtobufCMessage *
new_message(Parse *P, const ProtobufCMessageDescriptor *d)
{
	ProtobufCMessage *m = pnew(P, d->sizeof_message);

	if (d->message_init != NULL)
		protobuf_c_message_init(d, m);
	else
		m->descriptor = d;
	return m;
}

static void parse_fields(Parse *P, const ProtobufCMessageDescriptor *d, ProtobufCMessage *msg,
			 char closer);
static void skip_message_body(Parse *P, char closer);

/* ---- numbers ---- */

static void
store_int(Parse *P, const Tok *t, int neg, const ProtobufCFieldDescriptor *f, void *dest)
{
	ProtobufCType type = f->type;
	uint64_t mag = t->ival;
	int is_64 = type == PROTOBUF_C_TYPE_INT64 || type == PROTOBUF_C_TYPE_SINT64 ||
		    type == PROTOBUF_C_TYPE_SFIXED64 || type == PROTOBUF_C_TYPE_UINT64 ||
		    type == PROTOBUF_C_TYPE_FIXED64;
	int is_signed = type == PROTOBUF_C_TYPE_INT32 || type == PROTOBUF_C_TYPE_SINT32 ||
			type == PROTOBUF_C_TYPE_SFIXED32 || type == PROTOBUF_C_TYPE_INT64 ||
			type == PROTOBUF_C_TYPE_SINT64 || type == PROTOBUF_C_TYPE_SFIXED64 ||
			type == PROTOBUF_C_TYPE_ENUM;

	if (is_signed) {
		int64_t v;

		if (neg) {
			if (mag > (uint64_t) INT64_MAX + 1)
				goto range;
			v = mag == (uint64_t) INT64_MAX + 1 ? INT64_MIN : -(int64_t) mag;
		} else {
			if (mag > (uint64_t) INT64_MAX)
				goto range;
			v = (int64_t) mag;
		}
		if (is_64) {
			memcpy(dest, &v, 8);
		} else {
			int32_t v32;

			if (v < INT32_MIN || v > INT32_MAX)
				goto range;
			v32 = (int32_t) v;
			memcpy(dest, &v32, 4);
		}
	} else {
		if (neg)			/* even -0 */
			goto range;
		if (is_64) {
			memcpy(dest, &mag, 8);
		} else {
			uint32_t v32;

			if (mag > UINT32_MAX)
				goto range;
			v32 = (uint32_t) mag;
			memcpy(dest, &v32, 4);
		}
	}
	return;
range:
	fail(P, PROTOBUF_C_TEXT_ERROR_RANGE, t->off, "field %s: number out of range", f->name);
}

static void
store_float(const ProtobufCFieldDescriptor *f, double d, void *dest)
{
	if (f->type == PROTOBUF_C_TYPE_FLOAT) {
		float fl;

		if (d > (double) FLT_MAX)	/* overflow is infinity */
			fl = INFINITY;
		else if (d < -(double) FLT_MAX)
			fl = -INFINITY;
		else
			fl = (float) d;
		memcpy(dest, &fl, sizeof fl);
	} else {
		memcpy(dest, &d, sizeof d);
	}
}

static int
is_numeric_type(ProtobufCType type)
{
	return type != PROTOBUF_C_TYPE_BOOL && type != PROTOBUF_C_TYPE_ENUM &&
	       type != PROTOBUF_C_TYPE_STRING && type != PROTOBUF_C_TYPE_BYTES &&
	       type != PROTOBUF_C_TYPE_MESSAGE;
}

/* ---- values ---- */

/*
 * One value of field `f` into `dest`. Returns 1, or 2 if it is an enum value
 * that is to be ignored.
 */
static int
parse_scalar(Parse *P, const ProtobufCFieldDescriptor *f, void *dest)
{
	ProtobufCType type = f->type;
	Tok t;
	int neg = 0;

	if (is_numeric_type(type)) {
		neg = accept_sym(P, '-');
		t = advance(P);
		if (type == PROTOBUF_C_TYPE_FLOAT || type == PROTOBUF_C_TYPE_DOUBLE) {
			double d;

			if (t.kind == T_INT && t.base == 10)
				d = (double) t.ival;
			else if (t.kind == T_FLOAT)
				d = t.fval;
			else if (ident_is(&t, "inf") || ident_is(&t, "infinity"))
				d = INFINITY;
			else if (ident_is(&t, "nan"))
				d = NAN;
			else
				fail(P, PROTOBUF_C_TEXT_ERROR_TYPE, t.off,
				     "field %s: a decimal number is expected", f->name);
			store_float(f, neg ? -d : d, dest);
		} else {
			if (t.kind != T_INT)
				fail(P, PROTOBUF_C_TEXT_ERROR_TYPE, t.off,
				     "field %s: an integer is expected", f->name);
			store_int(P, &t, neg, f, dest);
		}
		return 1;
	}
	switch (type) {
	case PROTOBUF_C_TYPE_BOOL: {
		int b;

		t = advance(P);
		if (t.kind == T_IDENT && (t.len == 4 ? memcmp(t.text, "true", 4) == 0 ||
						       memcmp(t.text, "True", 4) == 0
						     : t.len == 1 && t.text[0] == 't'))
			b = 1;
		else if (t.kind == T_IDENT && (t.len == 5 ? memcmp(t.text, "false", 5) == 0 ||
							memcmp(t.text, "False", 5) == 0
						      : t.len == 1 && t.text[0] == 'f'))
			b = 0;
		else if (t.kind == T_INT && t.ival <= 1)
			b = (int) t.ival;
		else
			fail(P, PROTOBUF_C_TEXT_ERROR_TYPE, t.off,
			     "field %s: true or false is expected", f->name);
		*(protobuf_c_boolean *) dest = b;
		return 1;
	}
	case PROTOBUF_C_TYPE_ENUM: {
		const ProtobufCEnumDescriptor *e = f->descriptor;
		int32_t v;

		neg = accept_sym(P, '-');
		t = advance(P);
		if (t.kind == T_IDENT && !neg) {
			const ProtobufCEnumValue *ev;
			char *name = pnew(P, t.len + 1);

			memcpy(name, t.text, t.len);
			ev = e != NULL ? protobuf_c_enum_descriptor_get_value_by_name(e, name) : NULL;
			if (ev == NULL) {
				if (P->r->flags & PROTOBUF_C_TEXT_PARSER_IGNORE_UNKNOWN_ENUM_VALUES)
					return 2;
				fail(P, PROTOBUF_C_TEXT_ERROR_UNKNOWN_ENUM, t.off,
				     "field %s: unknown enum value", f->name);
			}
			v = ev->value;
		} else if (t.kind == T_INT) {
			store_int(P, &t, neg, f, &v);
			if (e != NULL && enum_is_closed(e) &&
			    protobuf_c_enum_descriptor_get_value(e, v) == NULL) {
				if (P->r->flags & PROTOBUF_C_TEXT_PARSER_IGNORE_UNKNOWN_ENUM_VALUES)
					return 2;
				fail(P, PROTOBUF_C_TEXT_ERROR_UNKNOWN_ENUM, t.off,
				     "field %s: unknown enum value", f->name);
			}
		} else {
			fail(P, PROTOBUF_C_TEXT_ERROR_TYPE, t.off,
			     "field %s: an enum name or number is expected", f->name);
		}
		memcpy(dest, &v, 4);
		return 1;
	}
	case PROTOBUF_C_TYPE_STRING: {
		t = advance(P);
		if (t.kind != T_STRING)
			fail(P, PROTOBUF_C_TEXT_ERROR_TYPE, t.off, "field %s: a string is expected",
			     f->name);
		if (!is_bd(f) && memchr(t.sval, '\0', t.slen) != NULL)
			fail(P, PROTOBUF_C_TEXT_ERROR_UTF8, t.off, "field %s: NUL in a string",
			     f->name);
		if (field_checks_utf8(f) && !protobuf_c_validate_utf8(t.slen, t.sval))
			fail(P, PROTOBUF_C_TEXT_ERROR_UTF8, t.off, "field %s: invalid UTF-8",
			     f->name);
		if (is_bd(f)) {		/* a length and the text, which may hold NULs */
			ProtobufCBinaryData *bd = dest;

			bd->len = t.slen;
			bd->data = t.slen > 0 ? (uint8_t *) t.sval : NULL;
			return 1;
		}
		*(char **) dest = t.sval;
		return 1;
	}
	case PROTOBUF_C_TYPE_BYTES: {
		ProtobufCBinaryData *bd = dest;

		t = advance(P);
		if (t.kind != T_STRING)
			fail(P, PROTOBUF_C_TEXT_ERROR_TYPE, t.off, "field %s: a string is expected",
			     f->name);
		bd->len = t.slen;
		bd->data = t.slen > 0 ? (uint8_t *) t.sval : NULL;
		return 1;
	}
	default:
		fail(P, PROTOBUF_C_TEXT_ERROR_UNSUPPORTED, t.off, "field %s: unknown field type",
		     f->name);
	}
	return 0;
}

/* `{ ... }` or `< ... >`: a message of type `d`. */
static ProtobufCMessage *
parse_message_value(Parse *P, const ProtobufCMessageDescriptor *d)
{
	Tok t = advance(P);
	char closer;
	ProtobufCMessage *m;

	if (is_sym(&t, '{'))
		closer = '}';
	else if (is_sym(&t, '<'))
		closer = '>';
	else
		syntax_error(P, &t, "\"{\" or \"<\"");
	if (d == NULL || (d->n_fields > 0 && d->fields[0].name == NULL))
		fail(P, PROTOBUF_C_TEXT_ERROR_UNSUPPORTED, t.off,
		     "message descriptor without field names");
	if (++P->depth > P->r->max_depth)
		fail(P, PROTOBUF_C_TEXT_ERROR_TOO_DEEP, t.off, "nested too deeply");
	m = new_message(P, d);
	parse_fields(P, d, m, closer);
	P->depth--;
	return m;
}

/* ---- maps: the last of equal keys wins ---- */

typedef struct {
	size_t *slots;		/* index + 1 into the entries, 0: empty */
	size_t cap;
} MapIndex;

static uint64_t
key_hash(const ProtobufCMessage *e, const ProtobufCFieldDescriptor *kf)
{
	const char *p = (const char *) e + kf->offset;
	uint64_t h = 1469598103934665603ull;
	size_t n, i;
	const char *s;

	if (kf->type == PROTOBUF_C_TYPE_STRING) {
		s = *(const char *const *) p;
		n = s != NULL ? strlen(s) : 0;
	} else {
		s = p;
		n = element_size(kf->type);
	}
	for (i = 0; i < n; i++)
		h = (h ^ (unsigned char) s[i]) * 1099511628211ull;
	return h;
}

static int
key_equal(const ProtobufCMessage *a, const ProtobufCMessage *b, const ProtobufCFieldDescriptor *kf)
{
	const char *pa = (const char *) a + kf->offset, *pb = (const char *) b + kf->offset;

	if (kf->type == PROTOBUF_C_TYPE_STRING) {
		const char *sa = *(const char *const *) pa, *sb = *(const char *const *) pb;

		return strcmp(sa != NULL ? sa : "", sb != NULL ? sb : "") == 0;
	}
	if (kf->type == PROTOBUF_C_TYPE_BOOL)
		return !*(const protobuf_c_boolean *) pa == !*(const protobuf_c_boolean *) pb;
	return memcmp(pa, pb, element_size(kf->type)) == 0;
}

/* The entry just pushed on `v` replaces an earlier one with the same key. */
static void
map_dedupe(Parse *P, Vec *v, MapIndex *mi, const ProtobufCFieldDescriptor *f)
{
	const ProtobufCMessageDescriptor *ed = f->descriptor;
	const ProtobufCFieldDescriptor *kf = ed != NULL ? field_by_id(ed, 1, PROTOBUF_C_TYPE_STRING) : NULL;
	ProtobufCMessage **entries = (ProtobufCMessage **) v->data;
	ProtobufCMessage *fresh = entries[v->n - 1];
	size_t i, h;

	if (kf == NULL && ed != NULL) {
		unsigned k;

		for (k = 0; k < ed->n_fields; k++)
			if (ed->fields[k].id == 1)
				kf = &ed->fields[k];
	}
	if (kf == NULL || kf->type == PROTOBUF_C_TYPE_MESSAGE || kf->type == PROTOBUF_C_TYPE_BYTES)
		return;
	if ((v->n) * 2 > mi->cap) {		/* (re)build the index */
		size_t ncap = mi->cap ? mi->cap * 2 : 16, k;
		size_t *ns;

		while (ncap < v->n * 2 + 2)
			ncap *= 2;
		ns = pnew(P, ncap * sizeof *ns);
		for (k = 0; k + 1 < v->n; k++) {
			for (i = key_hash(entries[k], kf) & (ncap - 1); ns[i] != 0;
			     i = (i + 1) & (ncap - 1))
				;
			ns[i] = k + 1;
		}
		mi->slots = ns;
		mi->cap = ncap;
	}
	h = key_hash(fresh, kf);
	for (i = h & (mi->cap - 1); mi->slots[i] != 0; i = (i + 1) & (mi->cap - 1)) {
		size_t at = mi->slots[i] - 1;

		if (key_equal(entries[at], fresh, kf)) {
			entries[at] = fresh;	/* the last one wins */
			v->n--;
			return;
		}
	}
	mi->slots[i] = v->n;		/* index + 1 of the fresh one */
}

/* A message value of field `f`, stored in `dest`: as a pointer to the
 * message, or, for a field that is_bd(), serialized. */
static void
parse_message_into(Parse *P, const ProtobufCFieldDescriptor *f, void *dest)
{
	ProtobufCMessage *m = parse_message_value(P, f->descriptor);
	ProtobufCBinaryData *bd = dest;
	size_t n;
	uint8_t *buf = NULL;

	if (!is_bd(f)) {
		*(ProtobufCMessage **) dest = m;
		return;
	}
	n = protobuf_c_message_get_packed_size(m);
	if (n > 0) {
		buf = pnew(P, n);
		protobuf_c_message_pack(m, buf);
	} else if (f->label != PROTOBUF_C_LABEL_REPEATED) {
		/* an empty message that is there */
		buf = (uint8_t *) protobuf_c_empty_string;
	}
	bd->len = n;
	bd->data = buf;
}

/* ---- fields ---- */

/* One value of a repeated field, pushed on its vector. */
static void
parse_repeated_element(Parse *P, const ProtobufCFieldDescriptor *f, Vec *v, MapIndex *mi)
{
	void *slot = vec_push(P, v);
	int rc;

	if (f->type == PROTOBUF_C_TYPE_MESSAGE) {
		parse_message_into(P, f, slot);
		if (f->flags & PROTOBUF_C_FIELD_FLAG_MAP)
			map_dedupe(P, v, mi, f);
		return;
	}
	rc = parse_scalar(P, f, slot);
	if (rc == 2) {			/* an ignored enum value: no element */
		v->n--;
		memset(slot, 0, v->elt);
	}
}

static void
skip_single(Parse *P)
{
	Tok t = advance(P);

	if (is_sym(&t, '{') || is_sym(&t, '<')) {
		if (++P->depth > P->r->max_depth)
			fail(P, PROTOBUF_C_TEXT_ERROR_TOO_DEEP, t.off, "nested too deeply");
		skip_message_body(P, t.sym == '{' ? '}' : '>');
		P->depth--;
		return;
	}
	if (is_sym(&t, '-'))
		t = advance(P);
	if (t.kind != T_IDENT && t.kind != T_INT && t.kind != T_FLOAT && t.kind != T_STRING)
		syntax_error(P, &t, "a value");
}

/* After the name of a field: the colon, if any, and the value or list. */
static void
skip_field_value(Parse *P)
{
	accept_sym(P, ':');
	if (accept_sym(P, '[')) {
		if (accept_sym(P, ']'))
			return;
		for (;;) {
			skip_single(P);
			if (accept_sym(P, ','))
				continue;
			if (!accept_sym(P, ']'))
				syntax_error(P, peek(P), "\",\" or \"]\"");
			return;
		}
	}
	skip_single(P);
}

/* The name of a field in brackets, after the '[': the text up to the ']'
 * without white space and comments (an extension, or the URL of an Any). */
static char *
bracket_name(Parse *P, size_t off)
{
	SBuf sb = { NULL, 0, 0 };

	for (;;) {
		int c;

		skip_space(P);
		c = peekc(P, 0);
		if (c == ']') {
			P->p++;
			break;
		}
		if (c == -1 || c < 0x21 || c >= 0x7f || c == '[' || c == '{' || c == '}')
			fail(P, PROTOBUF_C_TEXT_ERROR_SYNTAX, off, "bad name in brackets");
		sb_put(P, &sb, (char) c);
		P->p++;
	}
	sb_room(P, &sb, 0);
	sb.p[sb.n] = '\0';
	return sb.p;
}

static void
skip_message_body(Parse *P, char closer)
{
	for (;;) {
		Tok *t = peek(P);

		if (is_sym(t, closer)) {
			advance(P);
			return;
		}
		if (is_sym(t, '[')) {
			Tok b = advance(P);

			bracket_name(P, b.off);
		} else if (t->kind == T_IDENT) {
			advance(P);
		} else {
			syntax_error(P, t, "a field name or the closing bracket");
		}
		skip_field_value(P);
		if (!accept_sym(P, ';'))
			accept_sym(P, ',');
	}
}

static int
is_any(const ProtobufCMessageDescriptor *d)
{
	return d->name != NULL && strcmp(d->name, "google.protobuf.Any") == 0;
}

/* `[type.googleapis.com/pkg.Msg] { ... }`, a field of an Any. */
static void
parse_any_field(Parse *P, const ProtobufCMessageDescriptor *d, ProtobufCMessage *msg,
		const char *url, size_t off, uint8_t *seen)
{
	const ProtobufCFieldDescriptor *uf = field_by_id(d, 1, PROTOBUF_C_TYPE_STRING);
	const ProtobufCFieldDescriptor *vf = field_by_id(d, 2, PROTOBUF_C_TYPE_BYTES);
	const char *slash = strrchr(url, '/');
	const ProtobufCMessageDescriptor *ed;
	ProtobufCMessage *inner;
	size_t len;
	uint8_t *packed;

	if (uf == NULL || vf == NULL)
		fail(P, PROTOBUF_C_TEXT_ERROR_UNSUPPORTED, off,
		     "the descriptor of Any lacks type_url and value");
	if (seen[uf - d->fields] || seen[vf - d->fields])
		fail(P, PROTOBUF_C_TEXT_ERROR_DUPLICATE, off, "the Any is given twice");
	ed = (slash != NULL && slash[1] != '\0' && P->r->resolve != NULL)
	     ? P->r->resolve(P->r->resolve_data, slash + 1) : NULL;
	if (ed == NULL) {
		if (P->r->flags & PROTOBUF_C_TEXT_PARSER_IGNORE_UNKNOWN_FIELDS) {
			skip_field_value(P);
			return;
		}
		fail(P, PROTOBUF_C_TEXT_ERROR_UNSUPPORTED, off,
		     "the type of the Any (%.100s) is not known", slash != NULL ? slash + 1 : url);
	}
	accept_sym(P, ':');
	inner = parse_message_value(P, ed);
	len = protobuf_c_message_get_packed_size(inner);
	packed = pnew(P, len);
	protobuf_c_message_pack(inner, packed);
	*(char **) ((char *) msg + uf->offset) = (char *) url;
	((ProtobufCBinaryData *) ((char *) msg + vf->offset))->len = len;
	((ProtobufCBinaryData *) ((char *) msg + vf->offset))->data = len > 0 ? packed : NULL;
	seen[uf - d->fields] = seen[vf - d->fields] = 1;
}

static void
parse_fields(Parse *P, const ProtobufCMessageDescriptor *d, ProtobufCMessage *msg, char closer)
{
	size_t n = d->n_fields ? d->n_fields : 1, i;
	uint8_t *seen = pnew(P, n);
	Vec *vecs = pnew(P, n * sizeof *vecs);
	MapIndex *maps = pnew(P, n * sizeof *maps);

	for (i = 0; i < d->n_fields; i++)
		vecs[i].elt = is_bd(&d->fields[i]) ? sizeof(ProtobufCBinaryData)
							      : element_size(d->fields[i].type);
	for (;;) {
		Tok *t = peek(P);
		Tok name;
		const ProtobufCFieldDescriptor *f;
		size_t idx;

		if (closer == 0 ? t->kind == T_EOF : is_sym(t, closer)) {
			if (closer)
				advance(P);
			break;
		}
		if (t->kind == T_EOF)
			syntax_error(P, t, "a field name or the closing bracket");
		if (is_sym(t, '[')) {
			Tok b = advance(P);
			char *bn = bracket_name(P, b.off);

			if (is_any(d) && strchr(bn, '/') != NULL) {
				parse_any_field(P, d, msg, bn, b.off, seen);
			} else if (P->r->flags & PROTOBUF_C_TEXT_PARSER_IGNORE_UNKNOWN_FIELDS) {
				skip_field_value(P);
			} else {
				fail(P, PROTOBUF_C_TEXT_ERROR_UNSUPPORTED, b.off,
				     "extensions are not supported");
			}
			if (!accept_sym(P, ';'))
				accept_sym(P, ',');
			continue;
		}
		if (t->kind != T_IDENT)
			syntax_error(P, t, "a field name or the closing bracket");
		name = advance(P);
		f = find_field(d, name.text, name.len);
		if (f == NULL) {
			char shown[56];

			if (!(P->r->flags & PROTOBUF_C_TEXT_PARSER_IGNORE_UNKNOWN_FIELDS))
				fail(P, PROTOBUF_C_TEXT_ERROR_UNKNOWN_FIELD, name.off,
				     "unknown field \"%s\" in %s", printable(name.text, name.len, shown),
				     d->name);
			skip_field_value(P);
		} else {
			int colon = accept_sym(P, ':');
			int repeated = f->label == PROTOBUF_C_LABEL_REPEATED;
			void *member = (char *) msg + f->offset;

			idx = (size_t) (f - d->fields);
			if (!colon && f->type != PROTOBUF_C_TYPE_MESSAGE)
				syntax_error(P, peek(P), "\":\"");
			if (is_sym(peek(P), '[')) {
				if (!repeated)
					fail(P, PROTOBUF_C_TEXT_ERROR_TYPE, peek(P)->off,
					     "field %s is not repeated: no list", f->name);
				advance(P);
				if (!accept_sym(P, ']')) {
					for (;;) {
						if (is_sym(peek(P), ']'))	/* no trailing comma */
							syntax_error(P, peek(P), "a value");
						parse_repeated_element(P, f, &vecs[idx], &maps[idx]);
						if (accept_sym(P, ','))
							continue;
						if (!accept_sym(P, ']'))
							syntax_error(P, peek(P), "\",\" or \"]\"");
						break;
					}
				}
				seen[idx] = 1;
			} else if (repeated) {
				parse_repeated_element(P, f, &vecs[idx], &maps[idx]);
				seen[idx] = 1;
			} else {
				int rc;

				if (seen[idx])
					fail(P, PROTOBUF_C_TEXT_ERROR_DUPLICATE, name.off,
					     "field %s is given twice", f->name);
				if (f->flags & PROTOBUF_C_FIELD_FLAG_ONEOF) {
					uint32_t *oc = (uint32_t *) ((char *) msg + f->quantifier_offset);

					if (*oc != 0)
						fail(P, PROTOBUF_C_TEXT_ERROR_ONEOF, name.off,
						     "field %s: another member of its oneof is set",
						     f->name);
				}
				seen[idx] = 1;
				if (f->type == PROTOBUF_C_TYPE_MESSAGE) {
					parse_message_into(P, f, member);
					rc = 1;
				} else {
					rc = parse_scalar(P, f, member);
				}
				if (rc == 1) {
					if (f->flags & PROTOBUF_C_FIELD_FLAG_ONEOF)
						*(uint32_t *) ((char *) msg + f->quantifier_offset) = f->id;
					else
						mark_present(msg, f);
				}
			}
		}
		if (!accept_sym(P, ';'))
			accept_sym(P, ',');
	}
	for (i = 0; i < d->n_fields; i++) {
		const ProtobufCFieldDescriptor *f = &d->fields[i];

		if (f->label == PROTOBUF_C_LABEL_REPEATED && vecs[i].n > 0) {
			*(size_t *) ((char *) msg + f->quantifier_offset) = vecs[i].n;
			*(void **) ((char *) msg + f->offset) = vecs[i].data;
		} else if (f->label == PROTOBUF_C_LABEL_REQUIRED && !seen[i] &&
			   !(P->r->flags & PROTOBUF_C_TEXT_PARSER_ALLOW_PARTIAL)) {
			fail(P, PROTOBUF_C_TEXT_ERROR_REQUIRED, (size_t) (P->p - P->base),
			     "required field %s of %s is missing", f->name, d->name);
		}
	}
}

/* ------------------------------------------------------------------ */
/* the parser */

ProtobufCTextParser *
protobuf_c_text_parser_new(const ProtobufCTextParserOptions *options)
{
	ProtobufCTextParserOptions o;
	ProtobufCTextParser *r;
	ProtobufCAllocator *a;

	if (options == NULL)
		return NULL;
	memset(&o, 0, sizeof o);
	memcpy(&o, options,
	       options->struct_size < sizeof o ? options->struct_size : sizeof o);
	if (o.descriptor == NULL || o.on_message == NULL)
		return NULL;
	a = o.allocator != NULL ? o.allocator : &sys_allocator;
	r = a->alloc(a->allocator_data, sizeof *r);
	if (r == NULL)
		return NULL;
	memset(r, 0, sizeof *r);
	r->alloc = a;
	r->desc = o.descriptor;
	r->on_message = o.on_message;
	r->user_data = o.user_data;
	r->flags = o.flags;
	r->secure = (o.flags & PROTOBUF_C_TEXT_PARSER_SECURE) != 0;
	r->max_depth = o.max_depth != 0 ? o.max_depth : DEFAULT_MAX_DEPTH;
	r->max_size = o.max_size != 0 ? o.max_size : DEFAULT_MAX_SIZE;
	r->resolve = o.resolve;
	r->resolve_data = o.resolve_data;
	r->next_chunk = FIRST_CHUNK_SIZE;
	return r;
}

static void
parser_error(ProtobufCTextParser *r, ProtobufCTextErrorCode code, const char *msg)
{
	if (r->error.code != PROTOBUF_C_TEXT_ERROR_NONE)
		return;
	r->error.code = code;
	r->error.line = r->error.column = 1;
	snprintf(r->error.message, sizeof r->error.message, "%s", msg);
}

protobuf_c_boolean
protobuf_c_text_parser_feed(ProtobufCTextParser *r, const void *data, size_t len)
{
	if (r->error.code != PROTOBUF_C_TEXT_ERROR_NONE)
		return 0;
	if (r->finished) {
		parser_error(r, PROTOBUF_C_TEXT_ERROR_ABORTED, "the parser has finished");
		return 0;
	}
	if (len > r->max_size || r->len + len > r->max_size) {
		parser_error(r, PROTOBUF_C_TEXT_ERROR_TOO_LARGE, "too much text");
		return 0;
	}
	if (r->len + len > r->cap) {
		size_t cap = r->cap ? r->cap : 4096;
		char *nb;

		while (cap < r->len + len)
			cap *= 2;
		nb = r->alloc->alloc(r->alloc->allocator_data, cap);
		if (nb == NULL) {
			parser_error(r, PROTOBUF_C_TEXT_ERROR_NOMEM, "out of memory");
			return 0;
		}
		if (r->len > 0)
			memcpy(nb, r->buf, r->len);
		rd_free(r, r->buf, r->cap);
		r->buf = nb;
		r->cap = cap;
	}
	if (len > 0)
		memcpy(r->buf + r->len, data, len);
	r->len += len;
	return 1;
}

protobuf_c_boolean
protobuf_c_text_parser_finish(ProtobufCTextParser *r)
{
	Parse P;
	ProtobufCMessage *msg = NULL;
	int ok = 0;

	if (r->error.code != PROTOBUF_C_TEXT_ERROR_NONE)
		return 0;
	if (r->finished) {
		parser_error(r, PROTOBUF_C_TEXT_ERROR_ABORTED, "the parser has finished");
		return 0;
	}
	r->finished = 1;
	memset(&P, 0, sizeof P);
	P.r = r;
	P.base = P.p = r->buf != NULL ? r->buf : "";
	P.end = P.base + r->len;
	if (setjmp(P.jb) == 0) {
		if (r->desc->n_fields > 0 && r->desc->fields[0].name == NULL)
			fail(&P, PROTOBUF_C_TEXT_ERROR_UNSUPPORTED, 0,
			     "message descriptor without field names");
		msg = new_message(&P, r->desc);
		parse_fields(&P, r->desc, msg, 0);
		ok = 1;
	}
	if (ok && !r->on_message(msg, r->user_data)) {
		parser_error(r, PROTOBUF_C_TEXT_ERROR_ABORTED, "stopped by the callback");
		ok = 0;
	}
	arena_reset(r);
	if (r->buf != NULL && r->secure)
		wipe(r->buf, r->len);
	return ok;
}

const ProtobufCTextError *
protobuf_c_text_parser_error(const ProtobufCTextParser *r)
{
	return &r->error;
}

void
protobuf_c_text_parser_free(ProtobufCTextParser *r)
{
	ProtobufCAllocator *a;

	if (r == NULL)
		return;
	a = r->alloc;
	arena_reset(r);
	if (r->keep != NULL)
		rd_free(r, r->keep, CHUNK_HEADER + r->keep->cap);
	rd_free(r, r->buf, r->cap);
	if (r->secure)
		wipe(r, sizeof *r);
	a->free(a->allocator_data, r);
}

protobuf_c_boolean
protobuf_c_text_parse(const ProtobufCTextParserOptions *options, const char *text, size_t len,
		     ProtobufCTextError *error)
{
	ProtobufCTextParser *r = protobuf_c_text_parser_new(options);
	protobuf_c_boolean ok;

	if (r == NULL) {
		if (error != NULL) {
			memset(error, 0, sizeof *error);
			error->code = PROTOBUF_C_TEXT_ERROR_NOMEM;
			snprintf(error->message, sizeof error->message,
				 "bad options or out of memory");
		}
		return 0;
	}
	ok = protobuf_c_text_parser_feed(r, text, len) && protobuf_c_text_parser_finish(r);
	if (error != NULL)
		*error = *protobuf_c_text_parser_error(r);
	protobuf_c_text_parser_free(r);
	return ok;
}
