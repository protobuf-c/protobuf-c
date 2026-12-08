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
 * The .proto parser of the registry (protobuf_c_registry_parse_proto_string).
 *
 * Four steps: the lexer and a recursive descent parser make a syntax tree
 * (everything in an arena; errors longjmp out, so nothing has to be freed one
 * by one); the names of types are resolved; descriptors are built, with a
 * memory layout for the messages that pack, unpack and init work with; and the
 * descriptors are added to the registry, which then owns the arena.
 */

#include <errno.h>
#include <limits.h>
#include <locale.h>
#include <math.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "protobuf-c-registry.h"
#include "protobuf-c-registry-build.h"

/* ------------------------------------------------------------------ */
/* the arena */

/* ------------------------------------------------------------------ */
/* tokens */

/* ------------------------------------------------------------------ */
/* the lexer */

static int
cur(const Parser *P)
{
	return P->at < P->len ? (unsigned char) P->in[P->at] : -1;
}

static int
at(const Parser *P, size_t k)
{
	return P->at + k < P->len ? (unsigned char) P->in[P->at + k] : -1;
}

static void
step(Parser *P)
{
	if (P->at >= P->len)
		return;
	if (P->in[P->at] == '\n') {
		P->line++;
		P->col = 1;
	} else {
		P->col++;
	}
	P->at++;
}

static Pos
here(const Parser *P)
{
	Pos p = { P->at, P->line, P->col };

	return p;
}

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

static void
skip_space(Parser *P)
{
	for (;;) {
		int c = cur(P);

		if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' ||
		    c == '\v') {
			step(P);
		} else if (c == '/' && at(P, 1) == '/') {
			while (cur(P) != -1 && cur(P) != '\n')
				step(P);
		} else if (c == '/' && at(P, 1) == '*') {
			Pos start = here(P);

			step(P);
			step(P);
			while (!(cur(P) == '*' && at(P, 1) == '/')) {
				if (cur(P) == -1)
					fail(P, PROTOBUF_C_REGISTRY_ERROR_SYNTAX, start,
					     "unterminated comment");
				step(P);
			}
			step(P);
			step(P);
		} else {
			return;
		}
	}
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

/* At the opening quote. The decoded text is never longer than the source. */
static void
lex_string(Parser *P, Tok *t)
{
	int quote = cur(P);
	char *out;
	size_t n = 0, raw = 0;

	/* the source of the string bounds its decoded length: find its end */
	while (P->at + 1 + raw < P->len && P->in[P->at + 1 + raw] != quote &&
	       P->in[P->at + 1 + raw] != '\n')
		raw += P->in[P->at + 1 + raw] == '\\' ? 2 : 1;
	out = pnew(P, raw + 2);
	step(P);
	for (;;) {
		int c = cur(P);
		Pos epos = here(P);

		if (c == -1 || c == '\n')
			fail(P, PROTOBUF_C_REGISTRY_ERROR_SYNTAX, t->pos,
			     "unterminated string");
		step(P);
		if (c == quote)
			break;
		if (c != '\\') {
			out[n++] = (char) c;
			continue;
		}
		c = cur(P);
		step(P);
		switch (c) {
		case 'a': out[n++] = '\a'; break;
		case 'b': out[n++] = '\b'; break;
		case 'f': out[n++] = '\f'; break;
		case 'n': out[n++] = '\n'; break;
		case 'r': out[n++] = '\r'; break;
		case 't': out[n++] = '\t'; break;
		case 'v': out[n++] = '\v'; break;
		case '\\': case '\'': case '"': case '?': out[n++] = (char) c; break;
		case 'x': case 'X': {
			int v = 0, k;

			if (hexval(cur(P)) < 0)
				fail(P, PROTOBUF_C_REGISTRY_ERROR_SYNTAX, epos,
				     "\\x needs hexadecimal digits");
			for (k = 0; k < 2 && hexval(cur(P)) >= 0; k++) {
				v = v * 16 + hexval(cur(P));
				step(P);
			}
			out[n++] = (char) v;
			break;
		}
		case 'u': case 'U': {
			int digits = c == 'u' ? 4 : 8, k;
			uint32_t cp = 0;

			for (k = 0; k < digits; k++) {
				if (hexval(cur(P)) < 0)
					fail(P, PROTOBUF_C_REGISTRY_ERROR_SYNTAX, epos,
					     "bad unicode escape");
				cp = cp * 16 + (uint32_t) hexval(cur(P));
				step(P);
			}
			if (cp > 0x10FFFF || (cp >= 0xD800 && cp < 0xE000))
				fail(P, PROTOBUF_C_REGISTRY_ERROR_SYNTAX, epos,
				     "bad unicode escape");
			n += put_utf8(out + n, cp);
			break;
		}
		default:
			if (c >= '0' && c <= '7') {
				int v = c - '0', k;

				for (k = 0; k < 2 && cur(P) >= '0' && cur(P) <= '7'; k++) {
					v = v * 8 + (cur(P) - '0');
					step(P);
				}
				out[n++] = (char) v;
			} else {
				fail(P, PROTOBUF_C_REGISTRY_ERROR_SYNTAX, epos,
				     "bad escape in string");
			}
		}
	}
	out[n] = '\0';
	t->kind = T_STRING;
	t->sval = out;
	t->slen = n;
}

static void
lex_number(Parser *P, Tok *t)
{
	size_t start = P->at;
	int is_float = 0;

	if (cur(P) == '0' && (at(P, 1) == 'x' || at(P, 1) == 'X')) {
		uint64_t v = 0;

		step(P);
		step(P);
		if (hexval(cur(P)) < 0)
			fail(P, PROTOBUF_C_REGISTRY_ERROR_SYNTAX, t->pos,
			     "bad hexadecimal number");
		while (hexval(cur(P)) >= 0) {
			if (v > (UINT64_MAX >> 4))
				fail(P, PROTOBUF_C_REGISTRY_ERROR_SYNTAX, t->pos,
				     "number too large");
			v = v * 16 + (uint64_t) hexval(cur(P));
			step(P);
		}
		t->kind = T_INT;
		t->ival = v;
	} else {
		while (is_digit(cur(P)))
			step(P);
		if (cur(P) == '.') {
			is_float = 1;
			step(P);
			while (is_digit(cur(P)))
				step(P);
		}
		if (cur(P) == 'e' || cur(P) == 'E') {
			int k = 1;

			if (at(P, k) == '+' || at(P, k) == '-')
				k++;
			if (is_digit(at(P, k))) {
				is_float = 1;
				while (k-- > 0)
					step(P);
				while (is_digit(cur(P)))
					step(P);
			}
		}
		if (is_float) {
			t->kind = T_FLOAT;
			t->fval = text_to_double(P->in + start, P->at - start);
			if (cur(P) == 'f' || cur(P) == 'F')
				step(P);
		} else {
			uint64_t v = 0;
			size_t i = start;
			int octal = P->in[start] == '0' && P->at - start > 1;

			for (; i < P->at; i++) {
				unsigned d = (unsigned) (P->in[i] - '0');

				if (octal && d > 7)
					fail(P, PROTOBUF_C_REGISTRY_ERROR_SYNTAX, t->pos,
					     "bad octal number");
				if (v > (UINT64_MAX - d) / (octal ? 8 : 10))
					fail(P, PROTOBUF_C_REGISTRY_ERROR_SYNTAX, t->pos,
					     "number too large");
				v = v * (octal ? 8 : 10) + d;
			}
			t->kind = T_INT;
			t->ival = v;
		}
	}
	if (is_alpha(cur(P)) || is_digit(cur(P)))
		fail(P, PROTOBUF_C_REGISTRY_ERROR_SYNTAX, here(P),
		     "a number is followed by letters");
}

static void
lex(Parser *P, Tok *t)
{
	int c;

	memset(t, 0, sizeof *t);
	skip_space(P);
	t->pos = here(P);
	c = cur(P);
	t->text = P->in + P->at;
	if (c == -1) {
		t->kind = T_EOF;
		return;
	}
	if (is_alpha(c)) {
		while (is_alpha(cur(P)) || is_digit(cur(P)))
			step(P);
		t->kind = T_IDENT;
	} else if (is_digit(c) || (c == '.' && is_digit(at(P, 1)))) {
		lex_number(P, t);
	} else if (c == '"' || c == '\'') {
		lex_string(P, t);
	} else if (c < 0x20 || c >= 0x7f || strchr("{}[]()<>=;,.:-+/*", c) == NULL) {
		fail(P, PROTOBUF_C_REGISTRY_ERROR_SYNTAX, t->pos,
		     "unexpected character 0x%02x", (unsigned) c);
	} else {
		step(P);
		t->kind = T_SYM;
		t->sym = (char) c;
	}
	t->len = (size_t) (P->in + P->at - t->text);
}

/* The next token without consuming it; `k` is 0, 1 or 2. */
static Tok *
peek(Parser *P, size_t k)
{
	while (P->n_la <= k) {
		lex(P, &P->la[P->n_la]);
		P->n_la++;
	}
	return &P->la[k];
}

static Tok
advance(Parser *P)
{
	Tok t = *peek(P, 0);

	memmove(&P->la[0], &P->la[1], (P->n_la - 1) * sizeof P->la[0]);
	P->n_la--;
	return t;
}

static int
is_kw(const Tok *t, const char *kw)
{
	return t->kind == T_IDENT && t->len == strlen(kw) && memcmp(t->text, kw, t->len) == 0;
}

static int
is_sym(const Tok *t, char c)
{
	return t->kind == T_SYM && t->sym == c;
}

static const char *
describe(const Tok *t, char *buf, size_t n)
{
	if (t->kind == T_EOF)
		return "the end of the text";
	if (t->kind == T_STRING)
		return "a string";
	snprintf(buf, n, "\"%.*s\"", (int) (t->len > 30 ? 30 : t->len), t->text);
	return buf;
}

static void
syntax_error(Parser *P, const Tok *t, const char *expected)
{
	char buf[48];

	fail(P, PROTOBUF_C_REGISTRY_ERROR_SYNTAX, t->pos, "expected %s, found %s",
	     expected, describe(t, buf, sizeof buf));
}

static Tok
expect_sym(Parser *P, char c)
{
	Tok *t = peek(P, 0);
	char what[8];

	if (!is_sym(t, c)) {
		snprintf(what, sizeof what, "\"%c\"", c);
		syntax_error(P, t, what);
	}
	return advance(P);
}

static int
accept_sym(Parser *P, char c)
{
	if (is_sym(peek(P, 0), c)) {
		advance(P);
		return 1;
	}
	return 0;
}

static Tok
expect_ident(Parser *P, const char *what)
{
	Tok *t = peek(P, 0);

	if (t->kind != T_IDENT)
		syntax_error(P, t, what);
	return advance(P);
}

static void
expect_kw(Parser *P, const char *kw)
{
	Tok *t = peek(P, 0);

	if (!is_kw(t, kw))
		syntax_error(P, t, kw);
	advance(P);
}

static char *
ident_text(Parser *P, const Tok *t)
{
	return pstrndup(P, t->text, t->len);
}

/* ------------------------------------------------------------------ */
/* the parser: constants and options */

static const struct {
	const char *name;
	ProtobufCType type;
} scalar_types[] = {
	{ "double", PROTOBUF_C_TYPE_DOUBLE }, { "float", PROTOBUF_C_TYPE_FLOAT },
	{ "int32", PROTOBUF_C_TYPE_INT32 }, { "int64", PROTOBUF_C_TYPE_INT64 },
	{ "uint32", PROTOBUF_C_TYPE_UINT32 }, { "uint64", PROTOBUF_C_TYPE_UINT64 },
	{ "sint32", PROTOBUF_C_TYPE_SINT32 }, { "sint64", PROTOBUF_C_TYPE_SINT64 },
	{ "fixed32", PROTOBUF_C_TYPE_FIXED32 }, { "fixed64", PROTOBUF_C_TYPE_FIXED64 },
	{ "sfixed32", PROTOBUF_C_TYPE_SFIXED32 }, { "sfixed64", PROTOBUF_C_TYPE_SFIXED64 },
	{ "bool", PROTOBUF_C_TYPE_BOOL }, { "string", PROTOBUF_C_TYPE_STRING },
	{ "bytes", PROTOBUF_C_TYPE_BYTES }
};

static int
scalar_type_of(const Tok *t, ProtobufCType *out)
{
	size_t i;

	if (t->kind != T_IDENT)
		return 0;
	for (i = 0; i < sizeof scalar_types / sizeof scalar_types[0]; i++)
		if (is_kw(t, scalar_types[i].name)) {
			*out = scalar_types[i].type;
			return 1;
		}
	return 0;
}

/* Skip tokens up to and including the '}' that closes the '{' just consumed. */
static void
skip_braces(Parser *P)
{
	int depth = 1;

	while (depth > 0) {
		Tok t = advance(P);

		if (t.kind == T_EOF)
			fail(P, PROTOBUF_C_REGISTRY_ERROR_SYNTAX, t.pos, "unterminated \"{\"");
		if (is_sym(&t, '{'))
			depth++;
		else if (is_sym(&t, '}'))
			depth--;
	}
}

/* A constant, as in `x = <constant>` of an option or a default. */
static void
parse_const(Parser *P, Const *c)
{
	Tok t = advance(P);
	int neg = 0;

	memset(c, 0, sizeof *c);
	c->pos = t.pos;
	if (is_sym(&t, '-') || is_sym(&t, '+')) {
		neg = t.sym == '-';
		t = advance(P);
		if (t.kind != T_INT && t.kind != T_FLOAT &&
		    !(t.kind == T_IDENT && (is_kw(&t, "inf") || is_kw(&t, "nan"))))
			syntax_error(P, &t, "a number");
	}
	c->neg = neg;
	switch (t.kind) {
	case T_INT:
		c->kind = C_INT;
		c->ival = t.ival;
		break;
	case T_FLOAT:
		c->kind = C_FLOAT;
		c->fval = t.fval;
		break;
	case T_IDENT:
		c->kind = C_IDENT;
		c->sval = ident_text(P, &t);
		c->slen = t.len;
		break;
	case T_STRING: {
		/* adjacent strings are one */
		char *s = t.sval;
		size_t n = t.slen;

		while (peek(P, 0)->kind == T_STRING) {
			Tok u = advance(P);
			char *ns = pnew(P, n + u.slen + 1);

			memcpy(ns, s, n);
			memcpy(ns + n, u.sval, u.slen);
			s = ns;
			n += u.slen;
		}
		c->kind = C_STRING;
		c->sval = s;
		c->slen = n;
		break;
	}
	case T_SYM:
		if (t.sym == '{') {
			skip_braces(P);
			c->kind = C_AGGREGATE;
			break;
		}
		/* fall through */
	default:
		syntax_error(P, &t, "a value");
	}
}

/* An option name: `foo`, `(foo.bar).baz`. Returns the text of a plain one
 * and "" for others (extension options), which no one looks at. */
static const char *
parse_option_name(Parser *P)
{
	Tok t = peek(P, 0)[0];
	const char *plain = "";

	if (is_sym(&t, '(')) {
		advance(P);
		accept_sym(P, '.');
		expect_ident(P, "an option name");
		while (accept_sym(P, '.'))
			expect_ident(P, "an option name");
		expect_sym(P, ')');
	} else {
		Tok id = expect_ident(P, "an option name");

		plain = ident_text(P, &id);
	}
	while (is_sym(peek(P, 0), '.')) {
		advance(P);
		if (is_sym(peek(P, 0), '('))
			advance(P), expect_ident(P, "an option name"),
			expect_sym(P, ')');
		else
			expect_ident(P, "an option name");
		plain = "";
	}
	return plain;
}

static int
const_bool(Parser *P, const Const *c, const char *what)
{
	if (c->kind == C_IDENT && strcmp(c->sval, "true") == 0)
		return 1;
	if (c->kind == C_IDENT && strcmp(c->sval, "false") == 0)
		return 0;
	fail(P, PROTOBUF_C_REGISTRY_ERROR_OPTION, c->pos, "%s must be true or false", what);
	return 0;
}

/* `option name = value;` of any level: syntax checked, nothing kept except
 * what `name_out` (if not NULL) says. */
static void
parse_option_statement(Parser *P, const char **name_out, Const *value_out)
{
	Const c;
	const char *name;

	expect_kw(P, "option");
	name = parse_option_name(P);
	expect_sym(P, '=');
	parse_const(P, &c);
	expect_sym(P, ';');
	if (name_out != NULL)
		*name_out = name;
	if (value_out != NULL)
		*value_out = c;
}

/* `[ name = value, ... ]` of a field. */
static void
parse_field_options(Parser *P, Field *f)
{
	expect_sym(P, '[');
	do {
		Const c;
		const char *name = parse_option_name(P);

		expect_sym(P, '=');
		parse_const(P, &c);
		if (strcmp(name, "default") == 0) {
			f->has_default = 1;
			f->def = c;
		} else if (strcmp(name, "packed") == 0) {
			f->packed_set = 1;
			f->packed = const_bool(P, &c, "packed");
		} else if (strcmp(name, "deprecated") == 0) {
			f->deprecated = const_bool(P, &c, "deprecated");
		} else if (strcmp(name, "json_name") == 0) {
			if (c.kind != C_STRING)
				fail(P, PROTOBUF_C_REGISTRY_ERROR_OPTION, c.pos,
				     "json_name must be a string");
			f->json_name = c.sval;
		}
	} while (accept_sym(P, ','));
	expect_sym(P, ']');
}

/* ------------------------------------------------------------------ */
/* the parser: declarations */

/* A type name: `.a.b.C`, `a.b.C`, `C`. */
static char *
parse_type_name(Parser *P)
{
	char buf[512];
	size_t n = 0;
	Tok t;

	if (is_sym(peek(P, 0), '.'))
		buf[n++] = (char) advance(P).sym;
	for (;;) {
		t = expect_ident(P, "a type name");
		if (n + t.len + 2 >= sizeof buf)
			fail(P, PROTOBUF_C_REGISTRY_ERROR_SYNTAX, t.pos, "name too long");
		memcpy(buf + n, t.text, t.len);
		n += t.len;
		if (!is_sym(peek(P, 0), '.'))
			break;
		advance(P);
		buf[n++] = '.';
	}
	return pstrndup(P, buf, n);
}

static uint32_t
parse_field_number(Parser *P, Pos *pos)
{
	Tok t = advance(P);

	if (t.kind != T_INT)
		syntax_error(P, &t, "a field number");
	*pos = t.pos;
	if (t.ival == 0 || t.ival > MAX_FIELD_NUMBER ||
	    (t.ival >= 19000 && t.ival <= 19999))
		fail(P, PROTOBUF_C_REGISTRY_ERROR_FIELD_NUMBER, t.pos,
		     "field number %llu is not valid", (unsigned long long) t.ival);
	return (uint32_t) t.ival;
}

static Label
default_label(const Parser *P, Oneof *oneof)
{
	/* what protoc-gen-c makes of a field without a label: proto3 fields have
	 * no presence of their own (also in a oneof), proto2 oneof members are
	 * optional */
	(void) oneof;
	return P->syntax == 3 ? L_IMPLICIT : L_OPTIONAL;
}

static void parse_map_field(Parser *P, Message *m, Label label_unused);

/* `[label] type name = N [options];` inside a message or a oneof. */
static void
parse_field(Parser *P, Message *m, Oneof *oneof)
{
	Field *f = pnew(P, sizeof *f);
	Tok t = *peek(P, 0);
	int has_label = 0;
	Tok name;

	if (is_kw(&t, "optional") || is_kw(&t, "required") || is_kw(&t, "repeated")) {
		if (oneof != NULL)
			fail(P, PROTOBUF_C_REGISTRY_ERROR_SYNTAX, t.pos,
			     "fields in a oneof have no label");
		advance(P);
		has_label = 1;
		if (is_kw(&t, "required")) {
			if (P->syntax == 3)
				fail(P, PROTOBUF_C_REGISTRY_ERROR_SEMANTIC, t.pos,
				     "required is not allowed in proto3");
			f->label = L_REQUIRED;
		} else if (is_kw(&t, "repeated")) {
			f->label = L_REPEATED;
		} else {
			f->label = L_OPTIONAL;
		}
	} else if (oneof != NULL) {
		f->label = default_label(P, oneof);
	} else if (P->syntax == 2 && !(is_kw(&t, "map") && is_sym(peek(P, 1), '<'))) {
		syntax_error(P, &t, "\"optional\", \"required\" or \"repeated\"");
	} else {
		f->label = L_IMPLICIT;
	}
	t = *peek(P, 0);
	if (is_kw(&t, "group"))
		fail(P, PROTOBUF_C_REGISTRY_ERROR_UNSUPPORTED, t.pos,
		     "groups are not supported");
	if (is_kw(&t, "map") && is_sym(peek(P, 1), '<')) {
		if (has_label || oneof != NULL)
			fail(P, PROTOBUF_C_REGISTRY_ERROR_SEMANTIC, t.pos,
			     "a map field cannot have a label or be in a oneof");
		parse_map_field(P, m, 0);
		return;
	}
	f->pos_type = t.pos;
	if (scalar_type_of(&t, &f->ptype) && !is_sym(peek(P, 1), '.')) {
		advance(P);
		f->is_scalar = 1;
	} else {
		f->type_name = parse_type_name(P);
	}
	name = expect_ident(P, "a field name");
	f->pos_name = name.pos;
	f->name = ident_text(P, &name);
	expect_sym(P, '=');
	f->number = parse_field_number(P, &f->pos_number);
	if (is_sym(peek(P, 0), '['))
		parse_field_options(P, f);
	expect_sym(P, ';');
	f->oneof = oneof;
	if (oneof != NULL)
		oneof->n_fields++;
	add_field(m, f);
}

/* `map<K, V> name = N [options];` The entry message is made here. */
static void
parse_map_field(Parser *P, Message *m, Label label_unused)
{
	Field *f = pnew(P, sizeof *f), *key, *value;
	Tok t, name;
	Message *entry;
	char *entry_name;
	size_t en;

	(void) label_unused;
	advance(P);			/* map */
	expect_sym(P, '<');
	key = pnew(P, sizeof *key);
	value = pnew(P, sizeof *value);
	t = *peek(P, 0);
	key->pos_type = t.pos;
	if (!scalar_type_of(&t, &key->ptype) || key->ptype == PROTOBUF_C_TYPE_FLOAT ||
	    key->ptype == PROTOBUF_C_TYPE_DOUBLE || key->ptype == PROTOBUF_C_TYPE_BYTES)
		fail(P, PROTOBUF_C_REGISTRY_ERROR_SEMANTIC, t.pos,
		     "the key of a map must be an integer type, bool or string");
	advance(P);
	key->is_scalar = 1;
	expect_sym(P, ',');
	t = *peek(P, 0);
	value->pos_type = t.pos;
	if (is_kw(&t, "map") && is_sym(peek(P, 1), '<'))
		fail(P, PROTOBUF_C_REGISTRY_ERROR_SEMANTIC, t.pos,
		     "the value of a map cannot be a map");
	if (scalar_type_of(&t, &value->ptype) && !is_sym(peek(P, 1), '.')) {
		advance(P);
		value->is_scalar = 1;
	} else {
		value->type_name = parse_type_name(P);
	}
	expect_sym(P, '>');
	name = expect_ident(P, "a field name");
	f->pos_type = key->pos_type;
	f->pos_name = name.pos;
	f->name = ident_text(P, &name);
	expect_sym(P, '=');
	f->number = parse_field_number(P, &f->pos_number);
	if (is_sym(peek(P, 0), '['))
		parse_field_options(P, f);
	expect_sym(P, ';');

	/* the entry message: nested in m, with the key and the value as 1 and 2 */
	{
		char *c = camel(P, f->name);

		en = strlen(c);
		entry_name = pnew(P, en + 6);
		memcpy(entry_name, c, en);
		memcpy(entry_name + en, "Entry", 6);
	}
	entry = new_message(P, m, entry_name, name.pos);
	entry->is_map_entry = 1;
	key->name = "key";
	key->number = 1;
	key->label = default_label(P, NULL);
	key->pos_name = key->pos_number = name.pos;
	value->name = "value";
	value->number = 2;
	value->label = default_label(P, NULL);
	value->pos_name = value->pos_number = name.pos;
	add_field(entry, key);
	add_field(entry, value);
	f->label = L_REPEATED;
	f->is_map = 1;
	f->map_entry = entry;
	f->type_name = NULL;
	add_field(m, f);
}

static void
parse_oneof(Parser *P, Message *m)
{
	Oneof *o = pnew(P, sizeof *o);
	Tok name;

	advance(P);			/* oneof */
	name = expect_ident(P, "a oneof name");
	o->name = ident_text(P, &name);
	o->pos = name.pos;
	*m->oneofs_tail = o;
	m->oneofs_tail = &o->next;
	expect_sym(P, '{');
	while (!is_sym(peek(P, 0), '}')) {
		Tok *t = peek(P, 0);

		if (t->kind == T_EOF)
			syntax_error(P, t, "\"}\"");
		if (is_sym(t, ';'))
			advance(P);
		else if (is_kw(t, "option"))
			parse_option_statement(P, NULL, NULL);
		else
			parse_field(P, m, o);
	}
	advance(P);
	if (o->n_fields == 0)
		fail(P, PROTOBUF_C_REGISTRY_ERROR_SEMANTIC, o->pos,
		     "the oneof \"%s\" has no fields", o->name);
}

static int64_t
parse_reserved_number(Parser *P, int allow_negative, int64_t max)
{
	Tok t = advance(P);
	int neg = 0;

	if (is_sym(&t, '-') && allow_negative) {
		neg = 1;
		t = advance(P);
	}
	if (is_kw(&t, "max"))
		return max;
	if (t.kind != T_INT)
		syntax_error(P, &t, "a number");
	if (t.ival > (uint64_t) INT64_MAX / 2)
		fail(P, PROTOBUF_C_REGISTRY_ERROR_SYNTAX, t.pos, "number too large");
	return neg ? -(int64_t) t.ival : (int64_t) t.ival;
}

/* `reserved 2, 15, 9 to 11, 40 to max;` or `reserved "foo", "bar";` */
static void
parse_reserved(Parser *P, Range ***ranges_tail, Name ***names_tail, int is_enum)
{
	Tok t;

	advance(P);			/* reserved */
	t = *peek(P, 0);
	if (t.kind == T_STRING) {
		do {
			Name *n = pnew(P, sizeof *n);
			Tok s = advance(P);

			if (s.kind != T_STRING)
				syntax_error(P, &s, "a name in quotes");
			n->pos = s.pos;
			n->name = s.sval;
			**names_tail = n;
			*names_tail = &n->next;
		} while (accept_sym(P, ','));
	} else {
		do {
			Range *r = pnew(P, sizeof *r);
			int64_t max = is_enum ? INT32_MAX : MAX_FIELD_NUMBER;

			r->pos = peek(P, 0)->pos;
			r->lo = parse_reserved_number(P, is_enum, max);
			r->hi = r->lo;
			if (is_kw(peek(P, 0), "to")) {
				advance(P);
				r->hi = parse_reserved_number(P, is_enum, max);
			}
			/* as protoc: 32-bit numbers, positive for fields
			 * (it does not hold them to the largest field number) */
			if (r->lo < (is_enum ? INT32_MIN : 1) || r->lo > INT32_MAX ||
			    r->hi > INT32_MAX)
				fail(P, PROTOBUF_C_REGISTRY_ERROR_FIELD_NUMBER, r->pos,
				     "a reserved number is out of range");
			if (r->hi < r->lo)
				fail(P, PROTOBUF_C_REGISTRY_ERROR_SEMANTIC, r->pos,
				     "the end of a reserved range is before its start");
			**ranges_tail = r;
			*ranges_tail = &r->next;
		} while (accept_sym(P, ','));
	}
	expect_sym(P, ';');
}

/* `extensions`: the numbers set aside are not used, but they are checked as
 * protoc checks them. Options in brackets are ignored. */
static void
parse_extensions(Parser *P)
{
	advance(P);			/* extensions */
	do {
		Pos pos = peek(P, 0)->pos;
		int64_t lo = parse_reserved_number(P, 0, MAX_FIELD_NUMBER);
		int64_t hi = lo;

		if (is_kw(peek(P, 0), "to")) {
			advance(P);
			hi = parse_reserved_number(P, 0, MAX_FIELD_NUMBER);
		}
		if (lo < 1 || lo > MAX_FIELD_NUMBER || hi > MAX_FIELD_NUMBER)
			fail(P, PROTOBUF_C_REGISTRY_ERROR_FIELD_NUMBER, pos,
			     "extension numbers are from 1 to %u", MAX_FIELD_NUMBER);
		if (hi < lo)
			fail(P, PROTOBUF_C_REGISTRY_ERROR_SEMANTIC, pos,
			     "the end of an extension range is before its start");
	} while (accept_sym(P, ','));
	if (is_sym(peek(P, 0), '[')) {
		while (!is_sym(peek(P, 0), ';')) {
			if (peek(P, 0)->kind == T_EOF)
				syntax_error(P, peek(P, 0), "\";\"");
			advance(P);
		}
	}
	expect_sym(P, ';');
}

static void
parse_enum(Parser *P, Message *parent)
{
	Enum *e;
	Tok name;

	advance(P);			/* enum */
	name = expect_ident(P, "an enum name");
	e = new_enum(P, parent, ident_text(P, &name), name.pos);
	e->file = P->file;
	expect_sym(P, '{');
	while (!is_sym(peek(P, 0), '}')) {
		Tok *t = peek(P, 0);

		if (t->kind == T_EOF)
			syntax_error(P, t, "\"}\"");
		if (is_sym(t, ';')) {
			advance(P);
		} else if (is_kw(t, "option")) {
			const char *oname = "";
			Const c;

			parse_option_statement(P, &oname, &c);
			if (strcmp(oname, "allow_alias") == 0)
				e->allow_alias = const_bool(P, &c, "allow_alias");
		} else if (is_kw(t, "reserved")) {
			parse_reserved(P, &e->ranges_tail, &e->names_tail, 1);
		} else {
			EnumValue *v = pnew(P, sizeof *v);
			Tok vn = expect_ident(P, "an enum value name"), num;
			int neg = 0;

			v->name = ident_text(P, &vn);
			v->pos = vn.pos;
			expect_sym(P, '=');
			if (accept_sym(P, '-'))
				neg = 1;
			num = advance(P);
			if (num.kind != T_INT)
				syntax_error(P, &num, "a number");
			if (num.ival > (neg ? 2147483648ull : 2147483647ull))
				fail(P, PROTOBUF_C_REGISTRY_ERROR_SEMANTIC, num.pos,
				     "enum value out of range");
			v->number = neg ? (int32_t) -(int64_t) num.ival : (int32_t) num.ival;
			if (is_sym(peek(P, 0), '[')) {	/* options: none are used */
				advance(P);
				do {
					Const c;

					parse_option_name(P);
					expect_sym(P, '=');
					parse_const(P, &c);
				} while (accept_sym(P, ','));
				expect_sym(P, ']');
			}
			expect_sym(P, ';');
			*e->values_tail = v;
			e->values_tail = &v->next;
			e->n_values++;
		}
	}
	advance(P);
	if (e->n_values == 0)
		fail(P, PROTOBUF_C_REGISTRY_ERROR_SEMANTIC, e->pos,
		     "the enum \"%s\" has no values", e->name);
}

static void
parse_message(Parser *P, Message *parent, int depth)
{
	Message *m;
	Tok name;

	if (depth > MAX_NESTING)
		fail(P, PROTOBUF_C_REGISTRY_ERROR_SYNTAX, peek(P, 0)->pos,
		     "messages nested too deeply");
	advance(P);			/* message */
	name = expect_ident(P, "a message name");
	m = new_message(P, parent, ident_text(P, &name), name.pos);
	m->file = P->file;
	expect_sym(P, '{');
	for (;;) {
		Tok *t = peek(P, 0);

		if (is_sym(t, '}'))
			break;
		if (t->kind == T_EOF)
			syntax_error(P, t, "\"}\"");
		if (is_sym(t, ';')) {
			advance(P);
		} else if (is_kw(t, "message") && peek(P, 1)->kind == T_IDENT) {
			parse_message(P, m, depth + 1);
		} else if (is_kw(t, "enum") && peek(P, 1)->kind == T_IDENT) {
			parse_enum(P, m);
		} else if (is_kw(t, "oneof") && peek(P, 1)->kind == T_IDENT) {
			parse_oneof(P, m);
		} else if (is_kw(t, "option")) {
			parse_option_statement(P, NULL, NULL);
		} else if (is_kw(t, "reserved")) {
			parse_reserved(P, &m->ranges_tail, &m->names_tail, 0);
		} else if (is_kw(t, "extensions")) {
			parse_extensions(P);
		} else if (is_kw(t, "extend")) {
			advance(P);
			parse_type_name(P);
			expect_sym(P, '{');
			skip_braces(P);
		} else {
			parse_field(P, m, NULL);
		}
	}
	advance(P);
}

/* `( [stream] Type )` */
static const char *
parse_method_type(Parser *P, int *streaming)
{
	const char *name;

	expect_sym(P, '(');
	/* (a message may be called "stream") */
	if (is_kw(peek(P, 0), "stream") && !is_sym(peek(P, 1), ')') &&
	    !(is_sym(peek(P, 1), '.') && peek(P, 1)->pos.off ==
	      peek(P, 0)->pos.off + 6)) {
		advance(P);
		*streaming = 1;
	}
	name = parse_type_name(P);
	expect_sym(P, ')');
	return name;
}

static void
parse_service(Parser *P)
{
	Service *sv;
	Tok name;

	advance(P);			/* service */
	name = expect_ident(P, "a service name");
	sv = new_service(P, P->file, ident_text(P, &name), name.pos);
	expect_sym(P, '{');
	while (!is_sym(peek(P, 0), '}')) {
		Tok *t = peek(P, 0);
		Method *m;
		Tok mn;

		if (t->kind == T_EOF)
			syntax_error(P, t, "\"}\"");
		if (is_sym(t, ';')) {
			advance(P);
			continue;
		}
		if (is_kw(t, "option")) {
			parse_option_statement(P, NULL, NULL);
			continue;
		}
		expect_kw(P, "rpc");
		m = pnew(P, sizeof *m);
		mn = expect_ident(P, "a method name");
		m->name = ident_text(P, &mn);
		m->pos = mn.pos;
		m->input_name = parse_method_type(P, &m->client_streaming);
		expect_kw(P, "returns");
		m->output_name = parse_method_type(P, &m->server_streaming);
		if (accept_sym(P, '{')) {	/* options: none are used */
			while (!is_sym(peek(P, 0), '}')) {
				if (is_sym(peek(P, 0), ';'))
					advance(P);
				else if (is_kw(peek(P, 0), "option"))
					parse_option_statement(P, NULL, NULL);
				else
					syntax_error(P, peek(P, 0), "\"option\"");
			}
			advance(P);
		} else {
			expect_sym(P, ';');
		}
		add_method(sv, m);
	}
	advance(P);
}

static void
parse_file(Parser *P)
{
	Tok *t = peek(P, 0);

	if (is_kw(t, "edition") && is_sym(peek(P, 1), '='))
		fail(P, PROTOBUF_C_REGISTRY_ERROR_UNSUPPORTED, t->pos,
		     "editions are not supported");
	if (is_kw(t, "syntax") && is_sym(peek(P, 1), '=')) {
		Tok s;

		advance(P);
		advance(P);
		s = advance(P);
		if (s.kind != T_STRING)
			syntax_error(P, &s, "a string");
		if (strcmp(s.sval, "proto2") == 0)
			P->syntax = 2;
		else if (strcmp(s.sval, "proto3") == 0)
			P->syntax = 3;
		else
			fail(P, PROTOBUF_C_REGISTRY_ERROR_UNSUPPORTED, s.pos,
			     "unknown syntax \"%.20s\"", s.sval);
		expect_sym(P, ';');
	}
	for (;;) {
		t = peek(P, 0);
		if (t->kind == T_EOF)
			return;
		if (is_sym(t, ';')) {
			advance(P);
		} else if (is_kw(t, "package")) {
			char *name;

			advance(P);
			if (P->have_package)
				fail(P, PROTOBUF_C_REGISTRY_ERROR_SEMANTIC, t->pos,
				     "the package is declared twice");
			name = parse_type_name(P);
			if (name[0] == '.')
				fail(P, PROTOBUF_C_REGISTRY_ERROR_SYNTAX, t->pos,
				     "a package name does not start with a dot");
			expect_sym(P, ';');
			P->package = name;
			P->have_package = 1;
		} else if (is_kw(t, "import")) {
			advance(P);
			if (is_kw(peek(P, 0), "public") || is_kw(peek(P, 0), "weak"))
				advance(P);
			if (peek(P, 0)->kind != T_STRING)
				syntax_error(P, peek(P, 0), "a file name in quotes");
			advance(P);
			expect_sym(P, ';');
		} else if (is_kw(t, "option")) {
			parse_option_statement(P, NULL, NULL);
		} else if (is_kw(t, "message")) {
			parse_message(P, NULL, 0);
		} else if (is_kw(t, "enum")) {
			parse_enum(P, NULL);
		} else if (is_kw(t, "service")) {
			parse_service(P);
		} else if (is_kw(t, "extend")) {
			advance(P);
			parse_type_name(P);
			expect_sym(P, '{');
			skip_braces(P);
		} else {
			syntax_error(P, t, "a declaration (message, enum, ...)");
		}
	}
}


/* The features of what was parsed, from the syntax and the labels. */
static void
set_features(Parser *P)
{
	Message *m;
	Enum *e;

	pc_reg__syntax_features(&P->file->features, P->syntax);
	P->file->syntax = P->syntax;
	P->file->package = P->package;
	for (e = P->enums; e != NULL; e = e->next_all)
		e->features = P->file->features;
	for (m = P->messages; m != NULL; m = m->next_all) {
		Field *f;

		m->features = P->file->features;
		for (f = m->fields; f != NULL; f = f->next) {
			f->features = P->file->features;
			/* proto3 fields have no presence of their own unless
			 * `optional` says so; proto2 fields all have */
			f->features.field_presence =
				f->label == L_REQUIRED
				? PROTOBUF_C_FIELD_PRESENCE_LEGACY_REQUIRED
				: P->syntax == 3 && f->label != L_OPTIONAL
				  ? PROTOBUF_C_FIELD_PRESENCE_IMPLICIT
				  : PROTOBUF_C_FIELD_PRESENCE_EXPLICIT;
			if (f->packed_set)
				f->features.repeated_field_encoding = f->packed
				? PROTOBUF_C_REPEATED_FIELD_ENCODING_PACKED
				: PROTOBUF_C_REPEATED_FIELD_ENCODING_EXPANDED;
		}
	}
}

typedef struct {
	const char *str;
	size_t len;
} Text;

static void
parse_front(Parser *P, void *arg)
{
	const Text *t = arg;

	P->in = t->str;
	P->len = t->len;
	P->line = P->col = 1;
	P->syntax = 2;
	P->package = "";
	P->file = pnew(P, sizeof *P->file);
	parse_file(P);
	set_features(P);
}

protobuf_c_boolean
protobuf_c_registry_parse_proto_string(ProtobufCRegistry *registry,
				       size_t str_len, const char *str,
				       ProtobufCRegistryResult *result)
{
	Text t = { str != NULL ? str : "", str != NULL ? str_len : 0 };

	return pc_reg__build(registry, result, parse_front, &t, 0);
}
