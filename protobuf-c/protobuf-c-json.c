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
 * A streaming JSON reader for protobuf messages.
 *
 * Two layers:
 *
 *  - The scanner (protobuf_c_json_reader_feed) finds where each top-level
 *    object starts and ends, a byte at a time, tracking only string/escape
 *    state and a stack of open brackets, so it can stop and resume at any byte.
 *    It collects the text of an object that is split across calls in a buffer;
 *    an object that lies within one call is parsed in place.
 *
 *  - The decoder (parse_*) turns the complete text of one object into a
 *    message by recursive descent, guided by the descriptors. All of its memory
 *    comes from an arena that is emptied (and wiped, in secure mode) after the
 *    callback has seen the message, so nothing has to be freed one by one.
 */

#include <float.h>
#include <limits.h>
#include <locale.h>
#include <math.h>		/* NAN, INFINITY, isinf (no libm needed) */
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "protobuf-c-json.h"

#define DEFAULT_MAX_DEPTH	100
#define DEFAULT_MAX_VALUE	((size_t) 16 << 20)
#define FIRST_CHUNK_SIZE	((size_t) 8 << 10)
#define MAX_CHUNK_SIZE		((size_t) 1 << 20)
#define ALIGN			16
#define CHUNK_HEADER		32
#define MAX_NUMBER_DIGITS	70

/* ------------------------------------------------------------------ */
/* memory */

typedef struct Chunk Chunk;
struct Chunk {
	Chunk *next;
	size_t cap;		/* bytes after the header */
	size_t used;
};

enum { S_BETWEEN, S_VALUE };

struct ProtobufCJsonReader {
	const ProtobufCMessageDescriptor *desc;
	ProtobufCJsonMessageFn on_message;
	void *user_data;
	unsigned flags;
	unsigned max_depth;
	size_t max_value;
	ProtobufCAllocator *alloc;
	int secure;

	ProtobufCJsonError error;

	/* the scanner */
	int state;
	uint64_t offset, line, column;		/* of the next byte */
	uint64_t v_offset, v_line, v_column;	/* of the start of the value */
	unsigned depth;
	uint8_t *stack;				/* bit per level: 1 for an object */
	int in_string, escape;
	size_t n_values;
	char *buf;
	size_t buf_len, buf_cap;

	/* the arena */
	Chunk *cur;		/* newest chunk: where allocation goes */
	Chunk *keep;		/* the first chunk, kept across messages */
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

static void
rd_free(ProtobufCJsonReader *r, void *p, size_t size)
{
	if (p == NULL)
		return;
	if (r->secure)
		wipe(p, size);
	r->alloc->free(r->alloc->allocator_data, p);
}

static void *
arena_alloc(ProtobufCJsonReader *r, size_t n)
{
	Chunk *c = r->cur;
	void *p;

	n = (n + ALIGN - 1) & ~((size_t) ALIGN - 1);
	if (n == 0)
		n = ALIGN;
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

/* Empty the arena, wiping what was used (all of it, in secure mode). */
static void
arena_reset(ProtobufCJsonReader *r)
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
/* errors */

static void
set_error(ProtobufCJsonReader *r, ProtobufCJsonErrorCode code, uint64_t offset,
	  uint64_t line, uint64_t column, const char *fmt, va_list ap)
{
	if (r->error.code != PROTOBUF_C_JSON_ERROR_NONE)
		return;			/* the first one stands */
	r->error.code = code;
	r->error.offset = offset;
	r->error.line = line;
	r->error.column = column;
	vsnprintf(r->error.message, sizeof r->error.message, fmt, ap);
}

/* An error at the byte the scanner is about to look at. */
static int
scan_error(ProtobufCJsonReader *r, ProtobufCJsonErrorCode code, const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	set_error(r, code, r->offset, r->line, r->column, fmt, ap);
	va_end(ap);
	return 0;
}

/* The state of the decoder, which works on the text of one object. */
typedef struct {
	ProtobufCJsonReader *r;
	const char *base, *p, *end;
	unsigned depth;
} Parse;

static int
perr(Parse *ps, ProtobufCJsonErrorCode code, const char *fmt, ...)
{
	ProtobufCJsonReader *r = ps->r;
	uint64_t line = r->v_line, column = r->v_column;
	const char *q;
	va_list ap;

	for (q = ps->base; q < ps->p && q < ps->end; q++) {
		if (*q == '\n') {
			line++;
			column = 1;
		} else {
			column++;
		}
	}
	va_start(ap, fmt);
	set_error(r, code, r->v_offset + (uint64_t) (ps->p - ps->base), line,
		  column, fmt, ap);
	va_end(ap);
	return 0;
}

static int
nomem(Parse *ps)
{
	return perr(ps, PROTOBUF_C_JSON_ERROR_NOMEM, "out of memory");
}

/* A name from the input, made safe to put in a message. */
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
/* decoder: lexical level */

static void
skip_ws(Parse *ps)
{
	while (ps->p < ps->end &&
	       (*ps->p == ' ' || *ps->p == '\t' || *ps->p == '\n' || *ps->p == '\r'))
		ps->p++;
}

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

/* At the opening quote: find the closing one, checking the escapes, and leave
 * ps->p after it. */
static int
scan_string(Parse *ps, const char **raw, size_t *raw_len, int *has_escape)
{
	const char *start;

	*has_escape = 0;
	if (ps->p >= ps->end || *ps->p != '"')
		return perr(ps, PROTOBUF_C_JSON_ERROR_TYPE, "expected a string");
	start = ++ps->p;
	for (;;) {
		unsigned char c;

		if (ps->p >= ps->end)
			return perr(ps, PROTOBUF_C_JSON_ERROR_SYNTAX,
				    "unterminated string");
		c = (unsigned char) *ps->p;
		if (c == '"')
			break;
		if (c < 0x20)
			return perr(ps, PROTOBUF_C_JSON_ERROR_SYNTAX,
				    "control character in string");
		if (c == '\\') {
			*has_escape = 1;
			ps->p++;
			if (ps->p >= ps->end)
				return perr(ps, PROTOBUF_C_JSON_ERROR_SYNTAX,
					    "unterminated string");
			switch (*ps->p) {
			case '"': case '\\': case '/': case 'b': case 'f':
			case 'n': case 'r': case 't':
				break;
			case 'u':
				if (ps->end - ps->p < 5 || hex4(ps->p + 1) < 0)
					return perr(ps, PROTOBUF_C_JSON_ERROR_SYNTAX,
						    "bad \\u escape");
				ps->p += 4;
				break;
			default:
				return perr(ps, PROTOBUF_C_JSON_ERROR_SYNTAX,
					    "bad escape in string");
			}
		}
		ps->p++;
	}
	*raw = start;
	*raw_len = (size_t) (ps->p - start);
	ps->p++;			/* the closing quote */
	return 1;
}

/* At the start of an object member: its name. */
static int
expect_key(Parse *ps)
{
	skip_ws(ps);
	if (ps->p >= ps->end || *ps->p != '"')
		return perr(ps, PROTOBUF_C_JSON_ERROR_SYNTAX,
			    "a member name (a string) is expected");
	return 1;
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

/* Decode the escapes of a string found by scan_string() into the arena, NUL
 * terminated. The result is never longer than the raw text. */
static int
decode_string(Parse *ps, const char *raw, size_t raw_len, char **out,
	      size_t *out_len)
{
	char *o = arena_alloc(ps->r, raw_len + 1);
	size_t n = 0, i = 0;

	if (o == NULL)
		return nomem(ps);
	while (i < raw_len) {
		char c = raw[i++];

		if (c != '\\') {
			o[n++] = c;
			continue;
		}
		c = raw[i++];
		switch (c) {
		case 'b': o[n++] = '\b'; break;
		case 'f': o[n++] = '\f'; break;
		case 'n': o[n++] = '\n'; break;
		case 'r': o[n++] = '\r'; break;
		case 't': o[n++] = '\t'; break;
		case 'u': {
			unsigned cp = (unsigned) hex4(raw + i);

			i += 4;
			if (cp >= 0xD800 && cp < 0xDC00) {
				int lo;

				if (raw_len - i < 6 || raw[i] != '\\' ||
				    raw[i + 1] != 'u' ||
				    (lo = hex4(raw + i + 2)) < 0 ||
				    lo < 0xDC00 || lo > 0xDFFF)
					return perr(ps, PROTOBUF_C_JSON_ERROR_UTF8,
						    "unpaired surrogate in string");
				i += 6;
				cp = 0x10000 + ((cp - 0xD800) << 10) +
				     ((unsigned) lo - 0xDC00);
			} else if (cp >= 0xDC00 && cp <= 0xDFFF) {
				return perr(ps, PROTOBUF_C_JSON_ERROR_UTF8,
					    "unpaired surrogate in string");
			}
			n += put_utf8(o + n, cp);
			break;
		}
		default:		/* " \ / */
			o[n++] = c;
			break;
		}
	}
	o[n] = '\0';
	*out = o;
	*out_len = n;
	return 1;
}

/* A string in the input: decoded, in the arena. */
static int
parse_string_value(Parse *ps, char **out, size_t *out_len)
{
	const char *raw;
	size_t raw_len;
	int esc;

	if (!scan_string(ps, &raw, &raw_len, &esc))
		return 0;
	return decode_string(ps, raw, raw_len, out, out_len);
}

static int
literal(Parse *ps, const char *word)
{
	size_t n = strlen(word);

	if ((size_t) (ps->end - ps->p) < n || memcmp(ps->p, word, n) != 0)
		return perr(ps, PROTOBUF_C_JSON_ERROR_SYNTAX, "bad literal");
	ps->p += n;
	return 1;
}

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

/* Skip one value of any kind, checking that it is JSON. */
static int
skip_value(Parse *ps)
{
	int ok = 1;

	skip_ws(ps);
	if (ps->p >= ps->end)
		return perr(ps, PROTOBUF_C_JSON_ERROR_SYNTAX, "value expected");
	if (++ps->depth > ps->r->max_depth)
		return perr(ps, PROTOBUF_C_JSON_ERROR_TOO_DEEP, "nested too deeply");
	switch (*ps->p) {
	case '"': {
		const char *raw;
		size_t n;
		int esc;

		ok = scan_string(ps, &raw, &n, &esc);
		break;
	}
	case 't': ok = literal(ps, "true"); break;
	case 'f': ok = literal(ps, "false"); break;
	case 'n': ok = literal(ps, "null"); break;
	case '[':
		ps->p++;
		skip_ws(ps);
		if (ps->p < ps->end && *ps->p == ']') {
			ps->p++;
			break;
		}
		for (;;) {
			if (!skip_value(ps)) { ok = 0; break; }
			skip_ws(ps);
			if (ps->p < ps->end && *ps->p == ',') { ps->p++; continue; }
			if (ps->p < ps->end && *ps->p == ']') { ps->p++; break; }
			ok = perr(ps, PROTOBUF_C_JSON_ERROR_SYNTAX,
				  "',' or ']' expected");
			break;
		}
		break;
	case '{':
		ps->p++;
		skip_ws(ps);
		if (ps->p < ps->end && *ps->p == '}') {
			ps->p++;
			break;
		}
		for (;;) {
			const char *raw;
			size_t n;
			int esc;

			if (!expect_key(ps) || !scan_string(ps, &raw, &n, &esc)) {
				ok = 0;
				break;
			}
			skip_ws(ps);
			if (ps->p >= ps->end || *ps->p != ':') {
				ok = perr(ps, PROTOBUF_C_JSON_ERROR_SYNTAX,
					  "':' expected");
				break;
			}
			ps->p++;
			if (!skip_value(ps)) { ok = 0; break; }
			skip_ws(ps);
			if (ps->p < ps->end && *ps->p == ',') { ps->p++; continue; }
			if (ps->p < ps->end && *ps->p == '}') { ps->p++; break; }
			ok = perr(ps, PROTOBUF_C_JSON_ERROR_SYNTAX,
				  "',' or '}' expected");
			break;
		}
		break;
	default: {
		size_t n = lex_number(ps->p, ps->end);

		if (n == 0)
			ok = perr(ps, PROTOBUF_C_JSON_ERROR_SYNTAX,
				  "value expected");
		else
			ps->p += n;
		break;
	}
	}
	ps->depth--;
	return ok;
}

/* ------------------------------------------------------------------ */
/* decoder: numbers */

/*
 * Parse a JSON number (already known to match lex_number) as an integer, which
 * it is if its value is. Returns 0, 1 (out of range) or 2 (not integral).
 */
static int
number_to_integer(const char *t, size_t n, int *neg, uint64_t *mag)
{
	char dig[MAX_NUMBER_DIGITS + 1];
	size_t nd = 0, frac = 0, i = 0, lead;
	long exp = 0;
	int exp_neg = 0, any_digit;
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
	/* the value is dig[] * 10^e10, without its leading zeros */
	for (lead = 0; lead < nd && dig[lead] == '0'; lead++)
		;
	any_digit = lead < nd;
	if (!any_digit) {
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

/* Parse text (a JSON number, from a number or from a string) as a double. */
static int
text_to_double(const char *t, size_t n, double *out)
{
	char small[64];
	char *tmp = small;
	char *end;
	const char *point = localeconv()->decimal_point;
	size_t i;
	double d;

	if (n >= sizeof small - 8) {
		tmp = malloc(n + 8);
		if (tmp == NULL)
			return 0;
	}
	/* the text has '.', which strtod() reads as the locale's point */
	for (i = 0; i < n; i++)
		tmp[i] = (t[i] == '.' && point[0] != '\0') ? point[0] : t[i];
	tmp[n] = '\0';
	d = strtod(tmp, &end);
	i = (size_t) (end - tmp);
	if (tmp != small)
		free(tmp);
	if (i != n || isinf(d))
		return 0;
	*out = d;
	return 1;
}

/* Store the number in `text` (a JSON number) into `dest` as `type`. */
static int
store_number(Parse *ps, const ProtobufCFieldDescriptor *f, ProtobufCType type,
	     const char *text, size_t n, void *dest)
{
	const char *name = f->name != NULL ? f->name : "?";

	if (n == 0 || lex_number(text, text + n) != n)
		return perr(ps, PROTOBUF_C_JSON_ERROR_TYPE,
			    "field %s: not a number", name);
	if (type == PROTOBUF_C_TYPE_FLOAT || type == PROTOBUF_C_TYPE_DOUBLE) {
		double d;

		if (!text_to_double(text, n, &d))
			return perr(ps, PROTOBUF_C_JSON_ERROR_RANGE,
				    "field %s: number out of range", name);
		if (type == PROTOBUF_C_TYPE_FLOAT) {
			float fl;

			if (d > (double) FLT_MAX || d < -(double) FLT_MAX)
				return perr(ps, PROTOBUF_C_JSON_ERROR_RANGE,
					    "field %s: number out of range", name);
			fl = (float) d;
			memcpy(dest, &fl, sizeof fl);
		} else {
			memcpy(dest, &d, sizeof d);
		}
		return 1;
	} else {
		int neg;
		uint64_t mag;
		int rc = number_to_integer(text, n, &neg, &mag);
		int is_signed = type == PROTOBUF_C_TYPE_INT32 ||
				type == PROTOBUF_C_TYPE_SINT32 ||
				type == PROTOBUF_C_TYPE_SFIXED32 ||
				type == PROTOBUF_C_TYPE_INT64 ||
				type == PROTOBUF_C_TYPE_SINT64 ||
				type == PROTOBUF_C_TYPE_SFIXED64 ||
				type == PROTOBUF_C_TYPE_ENUM;
		int is_64 = type == PROTOBUF_C_TYPE_INT64 ||
			    type == PROTOBUF_C_TYPE_SINT64 ||
			    type == PROTOBUF_C_TYPE_SFIXED64 ||
			    type == PROTOBUF_C_TYPE_UINT64 ||
			    type == PROTOBUF_C_TYPE_FIXED64;

		if (rc == 2)
			return perr(ps, PROTOBUF_C_JSON_ERROR_RANGE,
				    "field %s: not an integer", name);
		if (rc == 1)
			return perr(ps, PROTOBUF_C_JSON_ERROR_RANGE,
				    "field %s: number out of range", name);
		if (is_signed) {
			int64_t v;

			if (neg) {
				if (mag > (uint64_t) INT64_MAX + 1)
					goto range;
				v = mag == (uint64_t) INT64_MAX + 1 ?
				    INT64_MIN : -(int64_t) mag;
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
			if (neg)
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
		return 1;
	range:
		return perr(ps, PROTOBUF_C_JSON_ERROR_RANGE,
			    "field %s: number out of range", name);
	}
}

/* ------------------------------------------------------------------ */
/* decoder: base64 */

static int
b64_value(unsigned char c)
{
	if (c >= 'A' && c <= 'Z') return c - 'A';
	if (c >= 'a' && c <= 'z') return c - 'a' + 26;
	if (c >= '0' && c <= '9') return c - '0' + 52;
	if (c == '+' || c == '-') return 62;
	if (c == '/' || c == '_') return 63;
	return -1;
}

/* Decode standard or URL-safe base64, padded or not. -1 on error. */
static long
base64_decode(const char *s, size_t n, uint8_t *out)
{
	size_t o = 0, i = 0;
	size_t pad = 0;

	while (n > 0 && s[n - 1] == '=' && pad < 3) {
		n--;
		pad++;
	}
	if (n % 4 == 1 || (pad > 0 && (n + pad) % 4 != 0))
		return -1;
	while (i + 4 <= n) {
		int a = b64_value((unsigned char) s[i]);
		int b = b64_value((unsigned char) s[i + 1]);
		int c = b64_value((unsigned char) s[i + 2]);
		int d = b64_value((unsigned char) s[i + 3]);

		if (a < 0 || b < 0 || c < 0 || d < 0)
			return -1;
		out[o++] = (uint8_t) ((a << 2) | (b >> 4));
		out[o++] = (uint8_t) ((b << 4) | (c >> 2));
		out[o++] = (uint8_t) ((c << 6) | d);
		i += 4;
	}
	if (n - i == 2) {
		int a = b64_value((unsigned char) s[i]);
		int b = b64_value((unsigned char) s[i + 1]);

		if (a < 0 || b < 0 || (b & 15) != 0)
			return -1;
		out[o++] = (uint8_t) ((a << 2) | (b >> 4));
	} else if (n - i == 3) {
		int a = b64_value((unsigned char) s[i]);
		int b = b64_value((unsigned char) s[i + 1]);
		int c = b64_value((unsigned char) s[i + 2]);

		if (a < 0 || b < 0 || c < 0 || (c & 3) != 0)
			return -1;
		out[o++] = (uint8_t) ((a << 2) | (b >> 4));
		out[o++] = (uint8_t) ((b << 4) | (c >> 2));
	}
	return (long) o;
}

/* ------------------------------------------------------------------ */
/* decoder: values */

static int parse_message_object(Parse *ps, const ProtobufCMessageDescriptor *desc,
				ProtobufCMessage **out);

/* Strings keep the bytes that JSON gave them; unless the field says otherwise
 * they have to be UTF-8. */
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

static size_t
element_size(ProtobufCType type)
{
	switch (type) {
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
		return sizeof(void *);
	case PROTOBUF_C_TYPE_BYTES:
		return sizeof(ProtobufCBinaryData);
	}
	return 0;
}

static int
is_numeric_type(ProtobufCType type)
{
	return type != PROTOBUF_C_TYPE_BOOL && type != PROTOBUF_C_TYPE_ENUM &&
	       type != PROTOBUF_C_TYPE_STRING && type != PROTOBUF_C_TYPE_BYTES &&
	       type != PROTOBUF_C_TYPE_MESSAGE;
}

static int
store_string(Parse *ps, const ProtobufCFieldDescriptor *f, char *s, size_t n,
	     void *dest)
{
	if (memchr(s, '\0', n) != NULL)
		return perr(ps, PROTOBUF_C_JSON_ERROR_UTF8,
			    "field %s: NUL in a string", f->name);
	if (field_checks_utf8(f) && !protobuf_c_validate_utf8(n, s))
		return perr(ps, PROTOBUF_C_JSON_ERROR_UTF8,
			    "field %s: invalid UTF-8", f->name);
	*(char **) dest = s;
	return 1;
}

/*
 * Parse one JSON value as an element of field `f` into `dest`. Returns 1, 0 on
 * error, or 2 if the value is an enum value that is being ignored.
 */
static int
parse_element(Parse *ps, const ProtobufCFieldDescriptor *f, void *dest)
{
	ProtobufCType type = f->type;

	skip_ws(ps);
	if (ps->p >= ps->end)
		return perr(ps, PROTOBUF_C_JSON_ERROR_SYNTAX, "value expected");
	if (*ps->p == 'n')
		return perr(ps, PROTOBUF_C_JSON_ERROR_TYPE,
			    "field %s: null is not allowed here", f->name);

	if (is_numeric_type(type)) {
		if (*ps->p == '"') {
			char *s;
			size_t n;

			if (!parse_string_value(ps, &s, &n))
				return 0;
			if ((type == PROTOBUF_C_TYPE_FLOAT ||
			     type == PROTOBUF_C_TYPE_DOUBLE) &&
			    !(n > 0 && lex_number(s, s + n) == n)) {
				double d;

				if (strcmp(s, "NaN") == 0)
					d = NAN;
				else if (strcmp(s, "Infinity") == 0)
					d = INFINITY;
				else if (strcmp(s, "-Infinity") == 0)
					d = -INFINITY;
				else
					return perr(ps, PROTOBUF_C_JSON_ERROR_TYPE,
						    "field %s: not a number", f->name);
				if (type == PROTOBUF_C_TYPE_FLOAT) {
					float fl = (float) d;

					memcpy(dest, &fl, sizeof fl);
				} else {
					memcpy(dest, &d, sizeof d);
				}
				return 1;
			}
			return store_number(ps, f, type, s, n, dest);
		} else {
			size_t n = lex_number(ps->p, ps->end);

			if (n == 0)
				return perr(ps, PROTOBUF_C_JSON_ERROR_TYPE,
					    "field %s: a number is expected", f->name);
			if (!store_number(ps, f, type, ps->p, n, dest))
				return 0;
			ps->p += n;
			return 1;
		}
	}

	switch (type) {
	case PROTOBUF_C_TYPE_BOOL: {
		protobuf_c_boolean b;

		if (*ps->p == 't') {
			if (!literal(ps, "true"))
				return 0;
			b = 1;
		} else if (*ps->p == 'f') {
			if (!literal(ps, "false"))
				return 0;
			b = 0;
		} else {
			return perr(ps, PROTOBUF_C_JSON_ERROR_TYPE,
				    "field %s: true or false is expected", f->name);
		}
		*(protobuf_c_boolean *) dest = b;
		return 1;
	}
	case PROTOBUF_C_TYPE_ENUM: {
		const ProtobufCEnumDescriptor *e = f->descriptor;
		int32_t v;

		if (*ps->p == '"') {
			char *s;
			size_t n;
			const ProtobufCEnumValue *ev;

			if (!parse_string_value(ps, &s, &n))
				return 0;
			ev = e != NULL ?
			     protobuf_c_enum_descriptor_get_value_by_name(e, s) : NULL;
			if (ev == NULL) {
				if (ps->r->flags &
				    PROTOBUF_C_JSON_READER_IGNORE_UNKNOWN_ENUM_VALUES)
					return 2;
				return perr(ps, PROTOBUF_C_JSON_ERROR_UNKNOWN_ENUM,
					    "field %s: unknown enum value", f->name);
			}
			v = ev->value;
		} else {
			size_t n = lex_number(ps->p, ps->end);

			if (n == 0)
				return perr(ps, PROTOBUF_C_JSON_ERROR_TYPE,
					    "field %s: an enum name or number is expected",
					    f->name);
			if (!store_number(ps, f, PROTOBUF_C_TYPE_ENUM, ps->p, n, &v))
				return 0;
			ps->p += n;
			if (e != NULL && enum_is_closed(e) &&
			    protobuf_c_enum_descriptor_get_value(e, v) == NULL) {
				if (ps->r->flags &
				    PROTOBUF_C_JSON_READER_IGNORE_UNKNOWN_ENUM_VALUES)
					return 2;
				return perr(ps, PROTOBUF_C_JSON_ERROR_UNKNOWN_ENUM,
					    "field %s: unknown enum value", f->name);
			}
		}
		memcpy(dest, &v, 4);
		return 1;
	}
	case PROTOBUF_C_TYPE_STRING: {
		char *s;
		size_t n;

		if (*ps->p != '"')
			return perr(ps, PROTOBUF_C_JSON_ERROR_TYPE,
				    "field %s: a string is expected", f->name);
		if (!parse_string_value(ps, &s, &n))
			return 0;
		return store_string(ps, f, s, n, dest);
	}
	case PROTOBUF_C_TYPE_BYTES: {
		const char *raw;
		size_t raw_len;
		int esc;
		ProtobufCBinaryData *bd = dest;
		uint8_t *data;
		long n;

		if (*ps->p != '"')
			return perr(ps, PROTOBUF_C_JSON_ERROR_TYPE,
				    "field %s: a base64 string is expected", f->name);
		if (!scan_string(ps, &raw, &raw_len, &esc))
			return 0;
		if (esc) {		/* base64 has nothing to escape */
			char *s;
			size_t sn;
			const char *save = ps->p;

			ps->p = raw - 1;
			if (!parse_string_value(ps, &s, &sn))
				return 0;
			ps->p = save;
			raw = s;
			raw_len = sn;
		}
		data = arena_alloc(ps->r, raw_len / 4 * 3 + 3);
		if (data == NULL)
			return nomem(ps);
		n = base64_decode(raw, raw_len, data);
		if (n < 0)
			return perr(ps, PROTOBUF_C_JSON_ERROR_BASE64,
				    "field %s: invalid base64", f->name);
		bd->len = (size_t) n;
		bd->data = n > 0 ? data : NULL;
		return 1;
	}
	case PROTOBUF_C_TYPE_MESSAGE: {
		ProtobufCMessage *m;

		if (*ps->p != '{')
			return perr(ps, PROTOBUF_C_JSON_ERROR_TYPE,
				    "field %s: an object is expected", f->name);
		if (!parse_message_object(ps, f->descriptor, &m))
			return 0;
		*(ProtobufCMessage **) dest = m;
		return 1;
	}
	default:
		return perr(ps, PROTOBUF_C_JSON_ERROR_UNSUPPORTED,
			    "field %s: unknown field type", f->name);
	}
}

/* Growing arrays in the arena. */
typedef struct {
	char *data;
	size_t n, cap, elt;
} Vec;

static void *
vec_push(Parse *ps, Vec *v)
{
	if (v->n == v->cap) {
		size_t cap = v->cap ? v->cap * 2 : 8;
		char *d = arena_alloc(ps->r, cap * v->elt);

		if (d == NULL) {
			nomem(ps);
			return NULL;
		}
		if (v->n > 0)
			memcpy(d, v->data, v->n * v->elt);
		v->data = d;
		v->cap = cap;
	}
	return v->data + v->n++ * v->elt;
}

/* The entry of a map is a message whose field 1 is the key and field 2 the
 * value. */
static const ProtobufCFieldDescriptor *
entry_field(const ProtobufCMessageDescriptor *entry, uint32_t id)
{
	unsigned i;

	for (i = 0; i < entry->n_fields; i++)
		if (entry->fields[i].id == id)
			return &entry->fields[i];
	return NULL;
}

/* The key of a map entry, from the string that the JSON object has for it. */
static int
parse_map_key(Parse *ps, const ProtobufCFieldDescriptor *kf, char *s, size_t n,
	      void *dest)
{
	switch (kf->type) {
	case PROTOBUF_C_TYPE_STRING:
		return store_string(ps, kf, s, n, dest);
	case PROTOBUF_C_TYPE_BOOL:
		if (strcmp(s, "true") == 0)
			*(protobuf_c_boolean *) dest = 1;
		else if (strcmp(s, "false") == 0)
			*(protobuf_c_boolean *) dest = 0;
		else
			return perr(ps, PROTOBUF_C_JSON_ERROR_TYPE,
				    "map key is not true or false");
		return 1;
	default:
		if (!is_numeric_type(kf->type) || kf->type == PROTOBUF_C_TYPE_FLOAT ||
		    kf->type == PROTOBUF_C_TYPE_DOUBLE)
			return perr(ps, PROTOBUF_C_JSON_ERROR_UNSUPPORTED,
				    "unsupported map key type");
		return store_number(ps, kf, kf->type, s, n, dest);
	}
}

static int
parse_map(Parse *ps, ProtobufCMessage *msg, const ProtobufCFieldDescriptor *f)
{
	const ProtobufCMessageDescriptor *ed = f->descriptor;
	const ProtobufCFieldDescriptor *kf, *vf;
	Vec v = { NULL, 0, 0, sizeof(void *) };

	if (ed == NULL || (kf = entry_field(ed, 1)) == NULL ||
	    (vf = entry_field(ed, 2)) == NULL)
		return perr(ps, PROTOBUF_C_JSON_ERROR_UNSUPPORTED,
			    "field %s: bad map descriptor", f->name);
	if (*ps->p != '{')
		return perr(ps, PROTOBUF_C_JSON_ERROR_TYPE,
			    "field %s: an object is expected", f->name);
	if (++ps->depth > ps->r->max_depth)
		return perr(ps, PROTOBUF_C_JSON_ERROR_TOO_DEEP, "nested too deeply");
	ps->p++;
	skip_ws(ps);
	if (ps->p < ps->end && *ps->p == '}') {
		ps->p++;
		goto done;
	}
	for (;;) {
		char *ks;
		size_t kn;
		ProtobufCMessage *entry, **slot;
		int rc;

		if (!expect_key(ps) || !parse_string_value(ps, &ks, &kn))
			return 0;
		skip_ws(ps);
		if (ps->p >= ps->end || *ps->p != ':')
			return perr(ps, PROTOBUF_C_JSON_ERROR_SYNTAX, "':' expected");
		ps->p++;
		entry = arena_alloc(ps->r, ed->sizeof_message);
		if (entry == NULL)
			return nomem(ps);
		if (ed->message_init != NULL)
			protobuf_c_message_init(ed, entry);
		else
			entry->descriptor = ed;
		if (!parse_map_key(ps, kf, ks, kn, (char *) entry + kf->offset))
			return 0;
		mark_present(entry, kf);
		rc = parse_element(ps, vf, (char *) entry + vf->offset);
		if (rc == 0)
			return 0;
		if (rc == 1) {
			mark_present(entry, vf);
			slot = vec_push(ps, &v);
			if (slot == NULL)
				return 0;
			*slot = entry;
		}
		skip_ws(ps);
		if (ps->p < ps->end && *ps->p == ',') {
			ps->p++;
			continue;
		}
		if (ps->p < ps->end && *ps->p == '}') {
			ps->p++;
			break;
		}
		return perr(ps, PROTOBUF_C_JSON_ERROR_SYNTAX, "',' or '}' expected");
	}
done:
	ps->depth--;
	*(size_t *) ((char *) msg + f->quantifier_offset) = v.n;
	*(void **) ((char *) msg + f->offset) = v.data;
	return 1;
}

static int
parse_array(Parse *ps, ProtobufCMessage *msg, const ProtobufCFieldDescriptor *f)
{
	Vec v = { NULL, 0, 0, element_size(f->type) };

	if (*ps->p != '[')
		return perr(ps, PROTOBUF_C_JSON_ERROR_TYPE,
			    "field %s: an array is expected", f->name);
	if (++ps->depth > ps->r->max_depth)
		return perr(ps, PROTOBUF_C_JSON_ERROR_TOO_DEEP, "nested too deeply");
	ps->p++;
	skip_ws(ps);
	if (ps->p < ps->end && *ps->p == ']') {
		ps->p++;
		goto done;
	}
	for (;;) {
		void *slot = vec_push(ps, &v);
		int rc;

		if (slot == NULL)
			return 0;
		rc = parse_element(ps, f, slot);
		if (rc == 0)
			return 0;
		if (rc == 2) {		/* an ignored enum value: no element */
			v.n--;
			memset(slot, 0, v.elt);
		}
		skip_ws(ps);
		if (ps->p < ps->end && *ps->p == ',') {
			ps->p++;
			continue;
		}
		if (ps->p < ps->end && *ps->p == ']') {
			ps->p++;
			break;
		}
		return perr(ps, PROTOBUF_C_JSON_ERROR_SYNTAX, "',' or ']' expected");
	}
done:
	ps->depth--;
	*(size_t *) ((char *) msg + f->quantifier_offset) = v.n;
	*(void **) ((char *) msg + f->offset) = v.data;
	return 1;
}

static int
parse_field(Parse *ps, ProtobufCMessage *msg, const ProtobufCFieldDescriptor *f,
	    uint8_t *seen)
{
	void *member = (char *) msg + f->offset;
	int rc;

	skip_ws(ps);
	if (ps->p < ps->end && *ps->p == 'n') {		/* null: not set */
		*seen = 1;
		return literal(ps, "null");
	}
	*seen = 2;
	if (f->label == PROTOBUF_C_LABEL_REPEATED) {
		if (f->flags & PROTOBUF_C_FIELD_FLAG_MAP)
			return parse_map(ps, msg, f);
		return parse_array(ps, msg, f);
	}
	if (f->flags & PROTOBUF_C_FIELD_FLAG_ONEOF) {
		uint32_t *oneof_case =
			(uint32_t *) ((char *) msg + f->quantifier_offset);

		if (*oneof_case != 0)
			return perr(ps, PROTOBUF_C_JSON_ERROR_ONEOF,
				    "field %s: another member of its oneof is set",
				    f->name);
		rc = parse_element(ps, f, member);
		if (rc == 1)
			*oneof_case = f->id;
		return rc != 0;
	}
	rc = parse_element(ps, f, member);
	if (rc == 1)
		mark_present(msg, f);
	return rc != 0;
}

/* The name of the field as protoc's default json_name has it: the underscores
 * removed and the letter after each capitalized. */
static int
camel_matches(const char *name, const char *key, size_t klen)
{
	size_t k = 0;
	int up = 0;

	for (; *name != '\0'; name++) {
		char c = *name;

		if (c == '_') {
			up = 1;
			continue;
		}
		if (up && c >= 'a' && c <= 'z')
			c = (char) (c - 'a' + 'A');
		up = 0;
		if (k >= klen || key[k++] != c)
			return 0;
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

static const ProtobufCFieldDescriptor *
find_field(const ProtobufCMessageDescriptor *desc, const char *key, size_t klen)
{
	unsigned i;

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
	for (i = 0; i < desc->n_fields; i++) {
		const ProtobufCFieldDescriptor *f = desc->fields + i;

		if (f->json_name != NULL) {
			if (strlen(f->json_name) == klen &&
			    memcmp(f->json_name, key, klen) == 0)
				return f;
		} else if (camel_matches(f->name, key, klen)) {
			return f;
		}
	}
	return NULL;
}

/* At the '{' of an object that is a message of type `desc`. */
static int
parse_message_object(Parse *ps, const ProtobufCMessageDescriptor *desc,
		     ProtobufCMessage **out)
{
	ProtobufCMessage *msg;
	uint8_t *seen;
	unsigned i;

	if (desc == NULL || (desc->n_fields > 0 && desc->fields[0].name == NULL))
		return perr(ps, PROTOBUF_C_JSON_ERROR_UNSUPPORTED,
			    "message descriptor without field names");
	if (desc->name != NULL && strncmp(desc->name, "google.protobuf.", 16) == 0)
		return perr(ps, PROTOBUF_C_JSON_ERROR_UNSUPPORTED,
			    "the well-known type %s is not supported", desc->name);
	if (++ps->depth > ps->r->max_depth)
		return perr(ps, PROTOBUF_C_JSON_ERROR_TOO_DEEP, "nested too deeply");
	msg = arena_alloc(ps->r, desc->sizeof_message);
	seen = arena_alloc(ps->r, desc->n_fields ? desc->n_fields : 1);
	if (msg == NULL || seen == NULL)
		return nomem(ps);
	if (desc->message_init != NULL)
		protobuf_c_message_init(desc, msg);
	else
		msg->descriptor = desc;

	ps->p++;			/* the '{' */
	skip_ws(ps);
	if (ps->p < ps->end && *ps->p == '}') {
		ps->p++;
	} else {
		for (;;) {
			const char *raw, *key, *key_pos;
			size_t raw_len, klen;
			int esc;
			const ProtobufCFieldDescriptor *f;

			if (!expect_key(ps))
				return 0;
			key_pos = ps->p;
			if (!scan_string(ps, &raw, &raw_len, &esc))
				return 0;
			key = raw;
			klen = raw_len;
			if (esc) {
				char *d;

				if (!decode_string(ps, raw, raw_len, &d, &klen))
					return 0;
				key = d;
			}
			skip_ws(ps);
			if (ps->p >= ps->end || *ps->p != ':')
				return perr(ps, PROTOBUF_C_JSON_ERROR_SYNTAX,
					    "':' expected");
			ps->p++;
			f = find_field(desc, key, klen);
			if (f == NULL) {
				char shown[56];

				if (!(ps->r->flags &
				      PROTOBUF_C_JSON_READER_IGNORE_UNKNOWN_FIELDS)) {
					ps->p = key_pos;	/* report the name */
					return perr(ps,
						    PROTOBUF_C_JSON_ERROR_UNKNOWN_FIELD,
						    "unknown field \"%s\" in %s",
						    printable(key, klen, shown),
						    desc->name);
				}
				if (!skip_value(ps))
					return 0;
			} else {
				uint8_t *s = seen + (f - desc->fields);

				if (*s != 0) {
					ps->p = key_pos;
					return perr(ps, PROTOBUF_C_JSON_ERROR_DUPLICATE,
						    "field %s is given twice", f->name);
				}
				if (!parse_field(ps, msg, f, s))
					return 0;
			}
			skip_ws(ps);
			if (ps->p < ps->end && *ps->p == ',') {
				ps->p++;
				continue;
			}
			if (ps->p < ps->end && *ps->p == '}') {
				ps->p++;
				break;
			}
			return perr(ps, PROTOBUF_C_JSON_ERROR_SYNTAX,
				    "',' or '}' expected");
		}
	}
	for (i = 0; i < desc->n_fields; i++)
		if (desc->fields[i].label == PROTOBUF_C_LABEL_REQUIRED &&
		    seen[i] != 2)
			return perr(ps, PROTOBUF_C_JSON_ERROR_REQUIRED,
				    "required field %s of %s is missing",
				    desc->fields[i].name, desc->name);
	ps->depth--;
	*out = msg;
	return 1;
}

/* ------------------------------------------------------------------ */
/* the scanner */

static int
emit(ProtobufCJsonReader *r, const char *text, size_t n)
{
	Parse ps;
	ProtobufCMessage *msg = NULL;
	int ok;

	ps.r = r;
	ps.base = ps.p = text;
	ps.end = text + n;
	ps.depth = 0;
	ok = parse_message_object(&ps, r->desc, &msg);
	if (ok && !r->on_message(msg, r->user_data)) {
		ps.p = ps.end;
		perr(&ps, PROTOBUF_C_JSON_ERROR_ABORTED, "stopped by the callback");
		ok = 0;
	}
	arena_reset(r);
	return ok;
}

static void
advance(ProtobufCJsonReader *r, char c)
{
	r->offset++;
	if (c == '\n') {
		r->line++;
		r->column = 1;
	} else {
		r->column++;
	}
}

static int
buf_append(ProtobufCJsonReader *r, const char *p, size_t n)
{
	if (r->buf_len + n > r->max_value)
		return scan_error(r, PROTOBUF_C_JSON_ERROR_TOO_LARGE,
				  "value longer than %lu bytes",
				  (unsigned long) r->max_value);
	if (r->buf_len + n > r->buf_cap) {
		size_t cap = r->buf_cap ? r->buf_cap : 1024;
		char *nb;

		while (cap < r->buf_len + n)
			cap *= 2;
		nb = r->alloc->alloc(r->alloc->allocator_data, cap);
		if (nb == NULL)
			return scan_error(r, PROTOBUF_C_JSON_ERROR_NOMEM,
					  "out of memory");
		if (r->buf_len > 0)
			memcpy(nb, r->buf, r->buf_len);
		rd_free(r, r->buf, r->buf_cap);
		r->buf = nb;
		r->buf_cap = cap;
	}
	memcpy(r->buf + r->buf_len, p, n);
	r->buf_len += n;
	return 1;
}

static void
buf_clear(ProtobufCJsonReader *r)
{
	if (r->secure && r->buf_len > 0)
		wipe(r->buf, r->buf_len);
	r->buf_len = 0;
}

ProtobufCJsonReader *
protobuf_c_json_reader_new(const ProtobufCJsonReaderOptions *options)
{
	ProtobufCJsonReaderOptions o;
	ProtobufCJsonReader *r;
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
	r->secure = (o.flags & PROTOBUF_C_JSON_READER_SECURE) != 0;
	r->max_depth = o.max_depth != 0 ? o.max_depth : DEFAULT_MAX_DEPTH;
	r->max_value = o.max_value_size != 0 ? o.max_value_size : DEFAULT_MAX_VALUE;
	r->next_chunk = FIRST_CHUNK_SIZE;
	r->line = r->column = 1;
	r->stack = a->alloc(a->allocator_data, r->max_depth / 8 + 1);
	if (r->stack == NULL) {
		a->free(a->allocator_data, r);
		return NULL;
	}
	return r;
}

protobuf_c_boolean
protobuf_c_json_reader_feed(ProtobufCJsonReader *r, const void *data, size_t len)
{
	const char *d = data;
	size_t i = 0;

	if (r->error.code != PROTOBUF_C_JSON_ERROR_NONE)
		return 0;
	while (i < len) {
		size_t start;
		int done = 0;

		if (r->state == S_BETWEEN) {
			char c = d[i];

			if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
				advance(r, c);
				i++;
				continue;
			}
			if ((r->flags & PROTOBUF_C_JSON_READER_SINGLE_VALUE) &&
			    r->n_values > 0)
				return scan_error(r, PROTOBUF_C_JSON_ERROR_TRAILING,
						  "data after the value");
			if (c != '{')
				return scan_error(r, PROTOBUF_C_JSON_ERROR_SYNTAX,
						  "a JSON object is expected");
			r->state = S_VALUE;
			r->v_offset = r->offset;
			r->v_line = r->line;
			r->v_column = r->column;
			r->depth = 0;
			r->in_string = r->escape = 0;
			buf_clear(r);
		}

		start = i;
		for (; i < len; i++) {
			char c = d[i];

			if (r->in_string) {
				if (r->escape)
					r->escape = 0;
				else if (c == '\\')
					r->escape = 1;
				else if (c == '"')
					r->in_string = 0;
			} else if (c == '"') {
				r->in_string = 1;
			} else if (c == '{' || c == '[') {
				if (r->depth >= r->max_depth)
					return scan_error(r,
						PROTOBUF_C_JSON_ERROR_TOO_DEEP,
						"nested deeper than %u", r->max_depth);
				if (c == '{')
					r->stack[r->depth / 8] |= (uint8_t) (1 << (r->depth % 8));
				else
					r->stack[r->depth / 8] &= (uint8_t) ~(1 << (r->depth % 8));
				r->depth++;
			} else if (c == '}' || c == ']') {
				int is_obj = (r->stack[(r->depth - 1) / 8] >>
					      ((r->depth - 1) % 8)) & 1;

				if (is_obj != (c == '}'))
					return scan_error(r,
						PROTOBUF_C_JSON_ERROR_SYNTAX,
						"mismatched '%c'", c);
				r->depth--;
				if (r->depth == 0)
					done = 1;
			}
			advance(r, c);
			if (done) {
				i++;
				break;
			}
		}

		if (done) {
			const char *text;
			size_t n;

			if (r->buf_len + (i - start) > r->max_value)
				return scan_error(r, PROTOBUF_C_JSON_ERROR_TOO_LARGE,
						  "value longer than %lu bytes",
						  (unsigned long) r->max_value);
			if (r->buf_len == 0) {	/* all in this call: in place */
				text = d + start;
				n = i - start;
			} else {
				if (!buf_append(r, d + start, i - start))
					return 0;
				text = r->buf;
				n = r->buf_len;
			}
			r->state = S_BETWEEN;
			r->n_values++;
			if (!emit(r, text, n)) {
				buf_clear(r);
				return 0;
			}
			buf_clear(r);
		} else if (!buf_append(r, d + start, i - start)) {
			return 0;
		}
	}
	return 1;
}

protobuf_c_boolean
protobuf_c_json_reader_finish(ProtobufCJsonReader *r)
{
	if (r->error.code != PROTOBUF_C_JSON_ERROR_NONE)
		return 0;
	if (r->state == S_VALUE)
		return scan_error(r, PROTOBUF_C_JSON_ERROR_INCOMPLETE,
				  "the input ends inside a value");
	if ((r->flags & PROTOBUF_C_JSON_READER_SINGLE_VALUE) && r->n_values == 0)
		return scan_error(r, PROTOBUF_C_JSON_ERROR_INCOMPLETE,
				  "the input holds no value");
	return 1;
}

const ProtobufCJsonError *
protobuf_c_json_reader_error(const ProtobufCJsonReader *r)
{
	return &r->error;
}

void
protobuf_c_json_reader_free(ProtobufCJsonReader *r)
{
	ProtobufCAllocator *a;

	if (r == NULL)
		return;
	a = r->alloc;
	arena_reset(r);
	if (r->keep != NULL)
		rd_free(r, r->keep, CHUNK_HEADER + r->keep->cap);
	rd_free(r, r->buf, r->buf_cap);
	rd_free(r, r->stack, r->max_depth / 8 + 1);
	if (r->secure)
		wipe(r, sizeof *r);
	a->free(a->allocator_data, r);
}
