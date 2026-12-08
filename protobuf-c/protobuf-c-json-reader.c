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
 * A streaming JSON reader for protobuf messages: the lexer.
 *
 * It looks at each byte once, checks that the input is JSON, and gives the
 * pieces to the builder (protobuf-c-json-builder.h), which knows the
 * descriptors and does all the converting: names, numbers, escapes, base64,
 * everything that depends on the type of a field. The lexer holds no text
 * itself: a string or a number that is split between calls to feed() goes to
 * the builder in the pieces it came in, so there is no limit to how the input
 * may be cut up, and no buffer to grow.
 */

#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "protobuf-c-json.h"
#include "protobuf-c-json-builder.h"
#include "protobuf-c-json-internal.h"

#define DEFAULT_MAX_DEPTH	100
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

struct ProtobufCJsonReader {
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

/* ------------------------------------------------------------------ */
/* errors */

static int
set_error(ProtobufCJsonReader *r, ProtobufCJsonErrorCode code, uint64_t off,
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
error_at(ProtobufCJsonReader *r, ProtobufCJsonErrorCode code, uint64_t off, const char *msg)
{
	return set_error(r, code, off, r->line, r->line_start, "%s", msg);
}

/* An error in the token that began at tok_off. */
static int
token_error(ProtobufCJsonReader *r, ProtobufCJsonErrorCode code, const char *msg)
{
	return set_error(r, code, r->tok_off, r->line, r->line_start, "%s", msg);
}

/* The builder failed: its message, at the token. */
static int
builder_failed(ProtobufCJsonReader *r)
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
token_start(ProtobufCJsonReader *r, uint64_t off)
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
top_is_object(const ProtobufCJsonReader *r)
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
push_container(ProtobufCJsonReader *r, bool is_object)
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
emit(ProtobufCJsonReader *r)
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
after_value(ProtobufCJsonReader *r)
{
	r->state = r->depth == 0 ? ST_TOP : ST_AFTER_VALUE;
}

/* The start of a value, at *p (not white space). Returns 0 on error, 2 for the
 * start of a comment (when they are skipped), else 1. */
static int
value_start(ProtobufCJsonReader *r, const char *d, const char **pp, const char *end)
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
		if (c == '/' && (r->flags & PROTOBUF_C_JSON_READER_SKIP_COMMENTS))
			return 2;		/* a comment: the caller skips it */
		return token_error(r, PROTOBUF_C_JSON_ERROR_SYNTAX, "a value is expected");
	}
	(void) end;
	*pp = p;
	return 1;
}

/* A '}' or ']' at p: the end of the container. */
static int
close_container(ProtobufCJsonReader *r, const char *d, const char *p)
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
#define COMMENT_IF_SLASH() do { if (c == '/' && (r->flags & PROTOBUF_C_JSON_READER_SKIP_COMMENTS)) \
	goto start_comment; } while (0)
#define NEXT_IF_AFTER_VALUE() do { if (r->state == ST_AFTER_VALUE) NEXT(state_after_value); } while (0)

protobuf_c_boolean
protobuf_c_json_reader_feed(ProtobufCJsonReader *r, const void *data, size_t len)
{
	const char *d = data, *p = d, *end = d + len;

	if (r->error.code != PROTOBUF_C_JSON_ERROR_NONE)
		return 0;
	if (r->on_message == NULL)
		return error_at(r, PROTOBUF_C_JSON_ERROR_UNSUPPORTED, r->consumed,
				"the reader has no on_message: use feed_document()");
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
			if ((r->flags & PROTOBUF_C_JSON_READER_SINGLE_VALUE) && r->n_values > 0)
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
	ProtobufCJsonReader *r;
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
	ProtobufCJsonReader *r = D->r;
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
protobuf_c_json_reader_feed_document(ProtobufCJsonReader *r, const char *data, size_t len,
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
	D.comments = (r->flags & PROTOBUF_C_JSON_READER_SKIP_COMMENTS) != 0;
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
protobuf_c_json_reader_finish(ProtobufCJsonReader *r)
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
	if ((r->flags & PROTOBUF_C_JSON_READER_SINGLE_VALUE) && r->n_values == 0) {
		token_start(r, r->consumed);
		return token_error(r, PROTOBUF_C_JSON_ERROR_INCOMPLETE, "the input holds no value");
	}
	return 1;
}

/* ------------------------------------------------------------------ */
/* the reader */

ProtobufCJsonReader *
protobuf_c_json_reader_new(const ProtobufCJsonReaderOptions *options)
{
	ProtobufCJsonReaderOptions o;
	BuilderOptions bo = { 0 };
	ProtobufCJsonReader *r;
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
	r->secure = (o.flags & PROTOBUF_C_JSON_READER_SECURE) != 0;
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
protobuf_c_json_reader_reset(ProtobufCJsonReader *r)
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
