/*
 * The builder (protobuf-c-json-builder.h) on its own, without a lexer: build
 * messages with calls, with pads so small that they move all the time, and
 * check every pointer afterwards; then build again and see that nothing
 * allocates any more.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "protobuf-c/protobuf-c-json-builder.h"
#include "protobuf-c/protobuf-c-text-print-helpers.h"
#include "t/json/json.pb-c.h"
#include "t/test-assert.h"

/* does the text have a backslash: what the lexer tells the builder */
static bool
has_bs(const char *p, size_t n)
{
	return memchr(p, '\\', n) != NULL;
}

#define OK(x) test_assert((x) == BUILDER_OK)
#define FAILS(x, code) do { test_assert((x) == BUILDER_ERROR); \
	test_assert(builder_error(b)->code == (code)); } while (0)

static void
name(Builder *b, const char *s)
{
	OK(builder_append_field_name(b, s, strlen(s), 1, 1, has_bs(s, strlen(s))));
}

/* a name or string given in two pieces, to make it go through the temporary pad */
static void
name2(Builder *b, const char *s)
{
	size_t h = strlen(s) / 2;

	OK(builder_append_field_name(b, s, h, 1, 0, has_bs(s, strlen(s))));
	OK(builder_append_field_name(b, s + h, strlen(s) - h, 0, 1, has_bs(s, strlen(s))));
}

static void
str(Builder *b, const char *s)
{
	size_t h = strlen(s) / 2;

	OK(builder_append_string(b, s, h, 1, 0, has_bs(s, strlen(s))));
	OK(builder_append_string(b, s + h, strlen(s) - h, 0, 1, has_bs(s, strlen(s))));
}

static void
whole(Builder *b, const char *s)
{
	OK(builder_append_string(b, s, strlen(s), 1, 1, has_bs(s, strlen(s))));
}

static void
num(Builder *b, const char *s)
{
	OK(builder_append_number(b, s, strlen(s), 1, 1));
}

static void
numi(Builder *b, long v)
{
	char buf[32];

	snprintf(buf, sizeof buf, "%ld", v);
	num(b, buf);
}

/* A bytes value: base64 in the JSON, in two pieces. */
static void
b64(Builder *b, const char *bytes, size_t n)
{
	char enc[PROTOBUF_C_TEXT_BASE64_SIZE(64)];
	size_t m = protobuf_c_text_print_base64(enc, (const uint8_t *) bytes, n);

	OK(builder_append_string(b, enc, m / 2, 1, 0, has_bs(enc, m / 2)));
	OK(builder_append_string(b, enc + m / 2, m - m / 2, 0, 1, has_bs(enc + m / 2, m - m / 2)));
}

/* One message with a bit of everything; n elements in each array. */
static void
build(Builder *b, int n)
{
	char buf[64];
	int i;

	OK(builder_begin_object(b));
	name(b, "i32"); num(b, "-5");
	name(b, "u64"); num(b, "1099511627776");
	name(b, "dbl"); num(b, "2.5");
	name(b, "flag"); OK(builder_set_bool(b, true));
	name(b, "str"); str(b, "hello, world");
	name(b, "data"); whole(b, "");			/* empty: still a pointer */
	name(b, "color");
	OK(builder_append_string(b, "RE", 2, 1, 0, has_bs("RE", 2)));
	OK(builder_append_string(b, "D", 1, 0, 1, has_bs("D", 1)));
	name2(b, "snakeCaseName"); str(b, "snake");
	name(b, "customName"); str(b, "renamed");
	name(b, "text"); whole(b, "in a oneof");

	name(b, "inner");
	OK(builder_begin_object(b));
	name(b, "name"); str(b, "the inner one");
	name(b, "value"); num(b, "7");
	OK(builder_end_object(b));

	name(b, "ints");
	OK(builder_begin_array(b));
	for (i = 0; i < n; i++)
		numi(b, i * 3);
	OK(builder_end_array(b));

	name(b, "strs");
	OK(builder_begin_array(b));
	for (i = 0; i < n; i++) {
		snprintf(buf, sizeof buf, "string number %d", i);
		str(b, buf);
	}
	OK(builder_end_array(b));

	name(b, "inners");
	OK(builder_begin_array(b));
	for (i = 0; i < n; i++) {
		OK(builder_begin_object(b));
		snprintf(buf, sizeof buf, "inner %d", i);
		name(b, "name"); str(b, buf);
		name(b, "value"); numi(b, i);
		OK(builder_end_object(b));
	}
	OK(builder_end_array(b));

	name(b, "blobs");
	OK(builder_begin_array(b));
	for (i = 0; i < n; i++) {
		snprintf(buf, sizeof buf, "blob%d", i);
		b64(b, buf, strlen(buf));
	}
	OK(builder_end_array(b));

	name(b, "colors");
	OK(builder_begin_array(b));
	for (i = 0; i < n; i++) {
		if (i % 2)
			num(b, "2");
		else
			whole(b, "RED");
	}
	OK(builder_end_array(b));

	name(b, "dbls");
	OK(builder_begin_array(b));
	for (i = 0; i < n; i++)
		{ char d[32]; snprintf(d, sizeof d, "%d.5", i); num(b, d); }
	OK(builder_end_array(b));

	/* a map: a JSON object, its entries are messages (level 1), whose values
	 * are messages (level 2) */
	name(b, "byId");
	OK(builder_begin_object(b));
	for (i = 0; i < n; i++) {
		snprintf(buf, sizeof buf, "%d", 100 + i);
		name(b, buf);
		OK(builder_begin_object(b));
		snprintf(buf, sizeof buf, "mapped %d", i);
		name(b, "name"); str(b, buf);
		name(b, "value"); numi(b, -i);
		OK(builder_end_object(b));
	}
	OK(builder_end_object(b));

	test_assert(builder_depth(b) == 1);
	OK(builder_end_object(b));
	test_assert(builder_done(b));
}

static void
check(const ProtobufCMessage *root, int n)
{
	const JsonTest__All *a = (const JsonTest__All *) root;
	char buf[64];
	int i;

	test_assert(a->base.descriptor == &json_test__all__descriptor);
	test_assert(a->i32 == -5);
	test_assert(a->u64 == 1ull << 40);
	test_assert(a->dbl == 2.5);
	test_assert(a->flag);
	test_assert(strcmp(a->str, "hello, world") == 0);
	test_assert(a->data.len == 0 && a->data.data != NULL);
	test_assert(a->color == JSON_TEST__COLOR__RED);
	test_assert(strcmp(a->snake_case_name, "snake") == 0);
	test_assert(strcmp(a->renamed, "renamed") == 0);
	test_assert(a->choice_case == JSON_TEST__ALL__CHOICE_TEXT);
	test_assert(strcmp(a->text, "in a oneof") == 0);
	test_assert(a->inner != NULL);
	test_assert(strcmp(a->inner->name, "the inner one") == 0 && a->inner->value == 7);

	test_assert(a->n_ints == (size_t) n);
	for (i = 0; i < n; i++)
		test_assert(a->ints[i] == i * 3);
	test_assert(a->n_strs == (size_t) n);
	for (i = 0; i < n; i++) {
		snprintf(buf, sizeof buf, "string number %d", i);
		test_assert(strcmp(a->strs[i], buf) == 0);
	}
	test_assert(a->n_inners == (size_t) n);
	for (i = 0; i < n; i++) {
		snprintf(buf, sizeof buf, "inner %d", i);
		test_assert(strcmp(a->inners[i]->name, buf) == 0);
		test_assert(a->inners[i]->value == i);
	}
	test_assert(a->n_blobs == (size_t) n);
	for (i = 0; i < n; i++) {
		snprintf(buf, sizeof buf, "blob%d", i);
		test_assert(a->blobs[i].len == strlen(buf));
		test_assert(memcmp(a->blobs[i].data, buf, a->blobs[i].len) == 0);
	}
	test_assert(a->n_colors == (size_t) n);
	for (i = 0; i < n; i++)
		test_assert(a->colors[i] == (i % 2 ? JSON_TEST__COLOR__GREEN : JSON_TEST__COLOR__RED));
	test_assert(a->n_dbls == (size_t) n);
	for (i = 0; i < n; i++)
		test_assert(a->dbls[i] == i + 0.5);
	test_assert(a->n_by_id == (size_t) n);
	for (i = 0; i < n; i++) {
		snprintf(buf, sizeof buf, "mapped %d", i);
		test_assert(a->by_id[i]->key == 100 + i);
		test_assert(strcmp(a->by_id[i]->value->name, buf) == 0);
		test_assert(a->by_id[i]->value->value == -i);
	}
	/* nothing given: left alone, still the defaults */
	test_assert(a->n_counts == 0 && a->counts == NULL);
	test_assert(a->i64 == 0);
}

static void
test_moves(size_t min_pad, bool secure)
{
	BuilderOptions o = { 0 };
	Builder *b;
	size_t moves;
	int round;

	o.min_pad_size = min_pad;
	o.flags = secure ? PROTOBUF_C_JSON_PARSER_SECURE : 0;
	b = builder_new(&json_test__all__descriptor, &o);
	test_assert(b != NULL);

	for (round = 0; round < 3; round++) {
		int n = round == 0 ? 3 : 200;	/* small, then big */

		build(b, n);
		check(builder_root(b), n);
		builder_reset(b);
	}
	/* the same again: the pads are big enough now, so no allocation */
	moves = builder_n_moves(b);
	test_assert(moves > 0 || min_pad >= 100000);
	build(b, 200);
	check(builder_root(b), 200);
	test_assert(builder_n_moves(b) == moves);
	builder_reset(b);
	builder_free(b);
}

static void
test_errors(void)
{
	BuilderOptions o = { 0 };
	Builder *b = builder_new(&json_test__all__descriptor, &o);

	/* an unknown field */
	OK(builder_begin_object(b));
	test_assert(builder_append_field_name(b, "nope", 4, 1, 1, has_bs("nope", 4)) == BUILDER_ERROR);
	test_assert(builder_error(b)->code == PROTOBUF_C_JSON_ERROR_UNKNOWN_FIELD);
	builder_reset(b);

	/* twice */
	OK(builder_begin_object(b));
	name(b, "i32"); num(b, "1");
	test_assert(builder_append_field_name(b, "i32", 3, 1, 1, has_bs("i32", 3)) == BUILDER_ERROR);
	test_assert(builder_error(b)->code == PROTOBUF_C_JSON_ERROR_DUPLICATE);
	builder_reset(b);

	/* two members of a oneof */
	OK(builder_begin_object(b));
	name(b, "text"); whole(b, "x");
	name(b, "big");
	test_assert(builder_append_number(b, "3", 1, 1, 1) == BUILDER_ERROR);
	test_assert(builder_error(b)->code == PROTOBUF_C_JSON_ERROR_ONEOF);
	builder_reset(b);

	/* the wrong type; a scalar where an array goes; a closed/unknown enum name */
	OK(builder_begin_object(b));
	name(b, "i32");
	test_assert(builder_set_bool(b, true) == BUILDER_ERROR);
	test_assert(builder_error(b)->code == PROTOBUF_C_JSON_ERROR_TYPE);
	builder_reset(b);
	OK(builder_begin_object(b));
	name(b, "ints");
	test_assert(builder_append_number(b, "1", 1, 1, 1) == BUILDER_ERROR);
	test_assert(builder_error(b)->code == PROTOBUF_C_JSON_ERROR_TYPE);
	builder_reset(b);
	OK(builder_begin_object(b));
	name(b, "color");
	test_assert(builder_append_string(b, "PURPLE", 6, 1, 1, has_bs("PURPLE", 6)) == BUILDER_ERROR);
	test_assert(builder_error(b)->code == PROTOBUF_C_JSON_ERROR_UNKNOWN_ENUM);
	builder_reset(b);

	/* a string with a NUL, and one that is not UTF-8 */
	OK(builder_begin_object(b));
	name(b, "str");
	test_assert(builder_append_string(b, "a\\u0000b", 8, 1, 1, has_bs("a\\u0000b", 8)) == BUILDER_ERROR);
	test_assert(builder_error(b)->code == PROTOBUF_C_JSON_ERROR_UTF8);
	builder_reset(b);
	OK(builder_begin_object(b));
	name(b, "str");
	test_assert(builder_append_string(b, "\xff", 1, 1, 1, has_bs("\xff", 1)) == BUILDER_ERROR);
	test_assert(builder_error(b)->code == PROTOBUF_C_JSON_ERROR_UTF8);
	builder_reset(b);

	/* null leaves the field unset, and counts as given */
	OK(builder_begin_object(b));
	name(b, "str"); OK(builder_set_null(b));
	test_assert(builder_append_field_name(b, "str", 3, 1, 1, has_bs("str", 3)) == BUILDER_ERROR);
	builder_reset(b);

	/* too deep */
	builder_free(b);
	o.max_depth = 1;
	b = builder_new(&json_test__all__descriptor, &o);
	OK(builder_begin_object(b));
	name(b, "inner");
	test_assert(builder_begin_object(b) == BUILDER_ERROR);
	test_assert(builder_error(b)->code == PROTOBUF_C_JSON_ERROR_TOO_DEEP);
	builder_free(b);

	/* unknown fields, ignored: the builder skips whatever value they have */
	o.max_depth = 0;
	o.flags = PROTOBUF_C_JSON_PARSER_IGNORE_UNKNOWN_FIELDS |
		  PROTOBUF_C_JSON_PARSER_IGNORE_UNKNOWN_ENUM_VALUES;
	b = builder_new(&json_test__all__descriptor, &o);
	OK(builder_begin_object(b));
	name(b, "nope1"); num(b, "12");
	name(b, "nope2"); whole(b, "text");
	name(b, "nope3");		/* {"a": [1, {"b": null}, "x"], "c": {}} */
	OK(builder_begin_object(b));
	name(b, "a");
	OK(builder_begin_array(b));
	num(b, "1");
	OK(builder_begin_object(b));
	name(b, "b"); OK(builder_set_null(b));
	OK(builder_end_object(b));
	whole(b, "x");
	OK(builder_end_array(b));
	name(b, "c");
	OK(builder_begin_object(b));
	OK(builder_end_object(b));
	OK(builder_end_object(b));
	name(b, "nope4");
	OK(builder_begin_array(b));
	OK(builder_end_array(b));
	name(b, "nope5"); OK(builder_set_bool(b, true));
	name(b, "color");
	whole(b, "PURPLE");		/* as null */
	name(b, "i32"); num(b, "4");
	OK(builder_end_object(b));
	test_assert(((const JsonTest__All *) builder_root(b))->color == 0);
	test_assert(((const JsonTest__All *) builder_root(b))->i32 == 4);
	builder_free(b);
}

static Builder *
fresh(const BuilderOptions *o)
{
	Builder *b = builder_new(&json_test__all__descriptor, o);

	OK(builder_begin_object(b));
	return b;
}

/* Strings, numbers and maps: what the builder converts. */
static void
test_parsing(void)
{
	BuilderOptions o = { 0 };
	Builder *b;
	const JsonTest__All *a;

	o.min_pad_size = 8;
	b = fresh(&o);

	/* escapes: \n, \", \\, \u00e9, and a surrogate pair for U+1F600, split anywhere */
	name(b, "str");
	{
		const char *raw = "a\\nb\\\"c\\\\d\\u00e9\\ud83d\\ude00e";
		size_t n = strlen(raw), i;

		for (i = 0; i < n; i++)
			OK(builder_append_string(b, raw + i, 1, i == 0, i == n - 1, has_bs(raw, n)));
	}
	/* an escaped name, in pieces */
	OK(builder_append_field_name(b, "sn\\u00", 6, 1, 0, true));
	OK(builder_append_field_name(b, "61keCase", 8, 0, 0, true));
	OK(builder_append_field_name(b, "Name", 4, 0, 1, true));
	whole(b, "x");
	/* 64 bit numbers: as numbers and as strings, up to the limits */
	name(b, "u64"); whole(b, "18446744073709551615");
	name(b, "i64"); OK(builder_append_number(b, "-9223372036854775", 17, 1, 0));
	OK(builder_append_number(b, "808", 3, 0, 1));
	name(b, "s64"); whole(b, "-9223372036854775808");
	name(b, "u32"); num(b, "4e9");
	name(b, "f32"); whole(b, "123");
	name(b, "flt"); whole(b, "NaN");
	name(b, "dbl"); whole(b, "-Infinity");
	/* base64: padded, unpadded, URL-safe, in pieces */
	name(b, "data"); OK(builder_append_string(b, "aGVsb", 5, 1, 0, has_bs("aGVsb", 5)));
	OK(builder_append_string(b, "G8s", 3, 0, 1, has_bs("G8s", 3)));
	name(b, "blobs");
	OK(builder_begin_array(b));
	whole(b, "");
	whole(b, "AQ==");
	whole(b, "AQI");
	whole(b, "-_8=");
	OK(builder_end_array(b));
	/* maps: string keys, number keys, bool keys, values of scalars */
	name(b, "counts");
	OK(builder_begin_object(b));
	name(b, "one"); num(b, "1");
	name(b, "t\\u0077o"); num(b, "2");
	OK(builder_end_object(b));
	name(b, "flags");
	OK(builder_begin_object(b));
	name(b, "true"); whole(b, "yes");
	name(b, "false"); whole(b, "no");
	OK(builder_end_object(b));
	OK(builder_end_object(b));

	a = (const JsonTest__All *) builder_root(b);
	test_assert(strcmp(a->str, "a\nb\"c\\d\xc3\xa9\xf0\x9f\x98\x80" "e") == 0);
	test_assert(strcmp(a->snake_case_name, "x") == 0);
	test_assert(a->u64 == UINT64_MAX);
	test_assert(a->i64 == INT64_MIN);
	test_assert(a->s64 == INT64_MIN);
	test_assert(a->u32 == 4000000000u);
	test_assert(a->f32 == 123);
	test_assert(a->flt != a->flt);
	test_assert(a->dbl < 0 && a->dbl * 0 != a->dbl * 0);
	test_assert(a->data.len == 6 && memcmp(a->data.data, "hello,", 6) == 0);
	test_assert(a->n_blobs == 4);
	test_assert(a->blobs[0].len == 0 && a->blobs[0].data != NULL);
	test_assert(a->blobs[1].len == 1 && a->blobs[1].data[0] == 1);
	test_assert(a->blobs[2].len == 2 && a->blobs[2].data[1] == 2);
	test_assert(a->blobs[3].len == 2 && a->blobs[3].data[0] == 0xfb && a->blobs[3].data[1] == 0xff);
	test_assert(a->n_counts == 2);
	test_assert(strcmp(a->counts[0]->key, "one") == 0 && a->counts[0]->value == 1);
	test_assert(strcmp(a->counts[1]->key, "two") == 0 && a->counts[1]->value == 2);
	test_assert(a->n_flags == 2);
	test_assert(a->flags[0]->key && strcmp(a->flags[0]->value, "yes") == 0);
	test_assert(!a->flags[1]->key && strcmp(a->flags[1]->value, "no") == 0);
	builder_free(b);

	/* number errors */
	b = fresh(&o);
	name(b, "i32");
	test_assert(builder_append_number(b, "2147483648", 10, 1, 1) == BUILDER_ERROR);
	test_assert(builder_error(b)->code == PROTOBUF_C_JSON_ERROR_RANGE);
	builder_free(b);
	b = fresh(&o);
	name(b, "i32");
	test_assert(builder_append_number(b, "1.5", 3, 1, 1) == BUILDER_ERROR);
	test_assert(builder_error(b)->code == PROTOBUF_C_JSON_ERROR_RANGE);
	builder_free(b);
	b = fresh(&o);
	name(b, "u32");
	test_assert(builder_append_number(b, "-1", 2, 1, 1) == BUILDER_ERROR);
	builder_free(b);
	b = fresh(&o);
	name(b, "i32");
	test_assert(builder_append_number(b, "01", 2, 1, 1) == BUILDER_ERROR);	/* not JSON */
	test_assert(builder_error(b)->code == PROTOBUF_C_JSON_ERROR_TYPE);
	builder_free(b);
	b = fresh(&o);
	name(b, "str");
	test_assert(builder_append_number(b, "1", 1, 1, 1) == BUILDER_ERROR);
	builder_free(b);
	/* base64 errors, a surrogate with no partner, a bad escape */
	b = fresh(&o);
	name(b, "data");
	test_assert(builder_append_string(b, "a!b=", 4, 1, 1, has_bs("a!b=", 4)) == BUILDER_ERROR);
	test_assert(builder_error(b)->code == PROTOBUF_C_JSON_ERROR_BASE64);
	builder_free(b);
	b = fresh(&o);
	name(b, "str");
	test_assert(builder_append_string(b, "\\ud800x", 8, 1, 1, has_bs("\\ud800x", 8)) == BUILDER_ERROR);
	test_assert(builder_error(b)->code == PROTOBUF_C_JSON_ERROR_UTF8);
	builder_free(b);
	b = fresh(&o);
	name(b, "str");
	test_assert(builder_append_string(b, "\\q", 2, 1, 1, has_bs("\\q", 2)) == BUILDER_ERROR);
	builder_free(b);
}

/* A descriptor from older generated code has no aux: the fields are found
 * by the name in the .proto, and by the JSON name that is derived. */
static void
test_no_aux(void)
{
	ProtobufCMessageDescriptor old = json_test__all__descriptor;
	ProtobufCFieldDescriptor *fields;
	BuilderOptions o = { 0 };
	Builder *b;
	unsigned i;

	old.aux = NULL;
	fields = malloc(old.n_fields * sizeof *fields);
	memcpy(fields, old.fields, old.n_fields * sizeof *fields);
	for (i = 0; i < old.n_fields; i++)
		if (fields[i].json_name != NULL && strcmp(fields[i].json_name, "snakeCaseName") == 0)
			fields[i].json_name = NULL;	/* as the old generator left it */
	old.fields = fields;
	o.min_pad_size = 8;
	b = builder_new(&old, &o);
	test_assert(b != NULL);
	OK(builder_begin_object(b));
	name(b, "snakeCaseName"); whole(b, "a");		/* derived from the name */
	name(b, "customName"); whole(b, "b");			/* a json_name */
	name(b, "i32"); num(b, "1");
	OK(builder_end_object(b));
	{
		const JsonTest__All *a = (const JsonTest__All *) builder_root(b);

		test_assert(strcmp(a->snake_case_name, "a") == 0 && strcmp(a->renamed, "b") == 0 && a->i32 == 1);
	}
	builder_reset(b);
	OK(builder_begin_object(b));
	name(b, "snake_case_name"); whole(b, "c");		/* the name in the .proto */
	OK(builder_end_object(b));
	test_assert(strcmp(((const JsonTest__All *) builder_root(b))->snake_case_name, "c") == 0);
	builder_free(b);
	free(fields);
}

int
main(void)
{
	test_moves(8, false);		/* moves constantly */
	test_moves(8, true);
	test_moves(64, false);
	test_moves(1 << 20, false);	/* never moves */
	test_errors();
	test_parsing();
	test_no_aux();
	printf("ok\n");
	return 0;
}
