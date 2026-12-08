/*
 * Tests for the text format parser and printer (protobuf-c-text.h).
 */

#include "t/test-assert.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <protobuf-c/protobuf-c-json.h>
#include <protobuf-c/protobuf-c-text.h>
#include "t/json/json.pb-c.h"
#include "t/json/json-proto2.pb-c.h"

#define ALL (&json_test__all__descriptor)

static char ctx[200];

#undef test_assert	/* this file prints its context too */
#define test_assert(x) do { if (!(x)) { fprintf(stderr, "FAIL [%s] %s (%s:%d)\n", ctx, #x, __FILE__, __LINE__); abort(); } } while (0)

/* ---- reading, to the bytes of the message ---- */

typedef struct {
	uint8_t *bytes;
	size_t len;
	int calls;
	int stop;
} Packed;

static protobuf_c_boolean
keep_packed(const ProtobufCMessage *m, void *data)
{
	Packed *p = data;

	p->len = protobuf_c_message_get_packed_size(m);
	p->bytes = malloc(p->len + 1);
	protobuf_c_message_pack(m, p->bytes);
	p->calls++;
	return !p->stop;
}

/* Read `text` in pieces of `chunk` bytes (0: at once). */
static int
read_with(const ProtobufCMessageDescriptor *desc, unsigned flags, const char *text, size_t chunk,
	  Packed *p, ProtobufCTextError *err, ProtobufCAllocator *alloc)
{
	ProtobufCTextParserOptions o = PROTOBUF_C_TEXT_PARSER_OPTIONS_INIT;
	ProtobufCTextParser *r;
	size_t len = strlen(text), i;
	int ok = 1;

	memset(p, 0, sizeof *p);
	o.descriptor = desc;
	o.on_message = keep_packed;
	o.user_data = p;
	o.flags = flags;
	o.allocator = alloc;
	r = protobuf_c_text_parser_new(&o);
	test_assert(r != NULL);
	if (chunk == 0)
		chunk = len ? len : 1;
	for (i = 0; ok && i < len; i += chunk)
		ok = protobuf_c_text_parser_feed(r, text + i, len - i < chunk ? len - i : chunk);
	if (ok)
		ok = protobuf_c_text_parser_finish(r);
	if (err != NULL)
		*err = *protobuf_c_text_parser_error(r);
	test_assert(ok == (protobuf_c_text_parser_error(r)->code == PROTOBUF_C_TEXT_ERROR_NONE));
	protobuf_c_text_parser_free(r);
	return ok;
}

/* The bytes of a message that the text must give, whichever way it is cut. */
static Packed
text_ok(const ProtobufCMessageDescriptor *desc, unsigned flags, const char *text)
{
	static const size_t chunks[] = { 0, 1, 3, 17 };
	Packed first = { NULL, 0, 0, 0 };
	size_t k;

	snprintf(ctx, sizeof ctx, "%.150s", text);
	for (k = 0; k < sizeof chunks / sizeof chunks[0]; k++) {
		Packed p;
		ProtobufCTextError err;

		if (!read_with(desc, flags, text, chunks[k], &p, &err, NULL)) {
			fprintf(stderr, "unexpected error %d at %llu:%llu: %s\ntext: %s\n", (int) err.code,
				(unsigned long long) err.line, (unsigned long long) err.column, err.message,
				text);
			abort();
		}
		test_assert(p.calls == 1);
		if (k == 0) {
			first = p;
		} else {
			test_assert(p.len == first.len && memcmp(p.bytes, first.bytes, p.len) == 0);
			free(p.bytes);
		}
	}
	return first;
}

/* The text must fail with `code` at the first byte of `where` (NULL: the end). */
static void
text_error(const ProtobufCMessageDescriptor *desc, unsigned flags, const char *text,
	   ProtobufCTextErrorCode code, const char *where)
{
	const char *at = where != NULL ? strstr(text, where) : text + strlen(text);
	size_t off, i, line = 1, col = 1;
	Packed p;
	ProtobufCTextError err, err1;

	snprintf(ctx, sizeof ctx, "%.150s", text);
	test_assert(at != NULL);
	off = (size_t) (at - text);
	for (i = 0; i < off; i++) {
		if (text[i] == '\n') {
			line++;
			col = 1;
		} else {
			col++;
		}
	}
	test_assert(!read_with(desc, flags, text, 0, &p, &err, NULL));
	if (err.code != code || err.offset != off || err.line != line || err.column != col)
		fprintf(stderr, "for: %s\n got error %d at %llu:%llu (offset %llu): %s\nwant error %d at %zu:%zu (offset %zu)\n",
			text, (int) err.code, (unsigned long long) err.line, (unsigned long long) err.column,
			(unsigned long long) err.offset, err.message, (int) code, line, col, off);
	test_assert(err.code == code && err.offset == off && err.line == line && err.column == col);
	test_assert(err.message[0] != '\0' && p.calls == 0);
	/* the same in one byte pieces */
	test_assert(!read_with(desc, flags, text, 1, &p, &err1, NULL));
	test_assert(err1.code == code && err1.offset == off);
}

static Packed
from_json(const ProtobufCMessageDescriptor *desc, const char *json)
{
	Packed p = { NULL, 0, 0, 0 };
	ProtobufCJsonParserOptions o = PROTOBUF_C_JSON_PARSER_OPTIONS_INIT;
	ProtobufCJsonParser *r;

	o.descriptor = desc;
	o.on_message = (ProtobufCJsonMessageFn) keep_packed;
	o.user_data = &p;
	r = protobuf_c_json_parser_new(&o);
	test_assert(protobuf_c_json_parser_feed(r, json, strlen(json)) && protobuf_c_json_parser_finish(r));
	protobuf_c_json_parser_free(r);
	return p;
}

#define SAME_BYTES(a, b) do { \
		test_assert((a).len == (b).len && memcmp((a).bytes, (b).bytes, (a).len) == 0); \
	} while (0)

/* ---- writing ---- */

static char *
text_of(const ProtobufCMessage *m, unsigned flags)
{
	uint8_t pad[64];
	ProtobufCBufferSimple out = PROTOBUF_C_BUFFER_SIMPLE_INIT(pad);
	ProtobufCTextPrintOptions o = PROTOBUF_C_TEXT_PRINT_OPTIONS_INIT;
	char *rv;

	o.flags = flags;
	test_assert(protobuf_c_text_print(m, (ProtobufCBuffer *) &out, &o));
	rv = malloc(out.len + 1);
	memcpy(rv, out.data, out.len);
	rv[out.len] = '\0';
	PROTOBUF_C_BUFFER_SIMPLE_CLEAR(&out);
	return rv;
}

#define EXPECT_TEXT(msg, flags, want) do { \
		char *got_ = text_of((const ProtobufCMessage *) (msg), flags); \
		if (strcmp(got_, want) != 0) \
			fprintf(stderr, "text mismatch at line %d:\n got: %s\nwant: %s\n", __LINE__, got_, want); \
		test_assert(strcmp(got_, want) == 0); \
		free(got_); \
	} while (0)

/* ---- tests ---- */

static const char big_json[] =
	"{\"i32\":-7,\"i64\":\"9007199254740993\",\"u32\":4294967295,\"u64\":\"1\","
	"\"s32\":-1,\"s64\":\"-1\",\"f32\":5,\"f64\":\"6\",\"sf32\":-5,\"sf64\":\"-6\","
	"\"flt\":0.1,\"dbl\":-1.5e300,\"flag\":true,\"str\":\"h\\u00e9llo\\n\\\"q\\\"\","
	"\"data\":\"AQID\",\"color\":\"RED\",\"inner\":{\"name\":\"n\",\"value\":3},"
	"\"ints\":[1,2,-3],\"strs\":[\"a\",\"\"],\"inners\":[{},{\"value\":9}],"
	"\"colors\":[\"GREEN\",5],\"blobs\":[\"\",\"AA==\"],\"dbls\":[0.5,-2],"
	"\"counts\":{\"a\":1,\"b\":2},\"byId\":{\"7\":{\"name\":\"s\"},\"-1\":{}},"
	"\"flags\":{\"true\":\"y\",\"false\":\"n\"},\"nested\":{\"name\":\"z\"},"
	"\"snakeCaseName\":\"sc\",\"customName\":\"cn\"}";

static const char big_text[] =
	"# the same message as big_json\n"
	"i32: -7  i64: 9007199254740993;  u32: 4294967295, u64: 1\n"
	"s32: -1 s64: -1 f32: 5 f64: 6 sf32: -5 sf64: -6\n"
	"flt: 0.1 dbl: -1.5e300 flag: true\n"
	"str: \"h\\303\\251llo\\n\\\"q\\\"\"\n"
	"data: \"\\001\\002\\003\"\n"
	"color: RED\n"
	"inner { name: \"n\" value: 3 }\n"
	"ints: [1, 2, -3]\n"
	"strs: \"a\" strs: \"\"\n"
	"inners {} inners < value: 9 >\n"
	"colors: [GREEN, 5]\n"
	"blobs: \"\" blobs: \"\\0\"\n"
	"dbls: 0.5 dbls: -2\n"
	"counts { key: \"a\" value: 1 }\n"
	"counts { key: \"b\" value: 2 }\n"
	"by_id { key: 7 value { name: \"s\" } }\n"
	"by_id { key: -1 value {} }\n"
	"flags { key: true value: \"y\" } flags { key: false value: \"n\" }\n"
	"nested: { name: \"z\" }\n"
	"snake_case_name: \"sc\"\n"
	"renamed: \"cn\"\n";

static void
test_same_as_json(void)
{
	Packed t = text_ok(ALL, 0, big_text), j = from_json(ALL, big_json);

	SAME_BYTES(t, j);
	test_assert(t.len > 100);
	free(t.bytes);
	free(j.bytes);
}

static void
test_syntax(void)
{
	Packed a, b;

	/* the same message, in forms the grammar allows */
	a = text_ok(ALL, 0, "i32: 1 str: \"x\" ints: [1, 2] inner { value: 5 }");
	b = text_ok(ALL, 0, "ints: 1  # one by one\nints: 2;\nstr: 'x',\ni32: 1\ninner: < value: 5 >");
	SAME_BYTES(a, b);
	free(b.bytes);
	b = text_ok(ALL, 0, "ints: [1] ints: [] ints: [2] inner<value:5>i32:1 str:\"x\"");
	SAME_BYTES(a, b);
	free(a.bytes);
	free(b.bytes);
	a = text_ok(ALL, 0, "");
	test_assert(a.len == 0);
	free(a.bytes);
	a = text_ok(ALL, 0, " \t\n\v\f\r# only a comment\n   # and another");
	test_assert(a.len == 0);
	free(a.bytes);

	/* a list of messages, in either brackets, mixed with lines */
	a = text_ok(ALL, 0, "inners [ {value: 1}, <value: 2>, {} ] inners { value: 4 }");
	{
		JsonTest__All *m = json_test__all__unpack(NULL, a.len, a.bytes);

		test_assert(m != NULL && m->n_inners == 4 && m->inners[0]->value == 1 &&
		       m->inners[1]->value == 2 && m->inners[2]->value == 0 && m->inners[3]->value == 4);
		json_test__all__free_unpacked(m, NULL);
	}
	free(a.bytes);

	/* strings: both quotes, concatenation with comments between, escapes */
	a = text_ok(ALL, 0, "str: \"a\" 'b' # c\n \"c\\\"\\'\\?\\\\\" \"\\a\\b\\f\\n\\r\\t\\v\"");
	{
		JsonTest__All *m = json_test__all__unpack(NULL, a.len, a.bytes);

		test_assert(strcmp(m->str, "abc\"'?\\\a\b\f\n\r\t\v") == 0);
		json_test__all__free_unpacked(m, NULL);
	}
	free(a.bytes);
	a = text_ok(ALL, 0, "str: \"\\x41\\x4a\\x4A3 \\101\\1012 \\u00e9\\U0001F600 \\xe2\\x82\\xac\"");
	{
		JsonTest__All *m = json_test__all__unpack(NULL, a.len, a.bytes);

		/* hex takes two digits and octal three, so the 3 and the 2 are text */
		test_assert(strcmp(m->str, "AJJ3 AA2 \xc3\xa9\xf0\x9f\x98\x80 \xe2\x82\xac") == 0);
		json_test__all__free_unpacked(m, NULL);
	}
	free(a.bytes);
	a = text_ok(ALL, 0, "data: \"\\0\\377\\x00\\xfF\"");
	{
		JsonTest__All *m = json_test__all__unpack(NULL, a.len, a.bytes);

		test_assert(m->data.len == 4 && m->data.data[0] == 0 && m->data.data[1] == 0xff &&
		       m->data.data[2] == 0 && m->data.data[3] == 0xff);
		json_test__all__free_unpacked(m, NULL);
	}
	free(a.bytes);

	/* a number may be followed by a separator or a bracket, but not by letters */
	a = text_ok(ALL, 0, "i32: 10,str: \"x\"");
	free(a.bytes);
	text_error(ALL, 0, "i32: 10str: \"x\"", PROTOBUF_C_TEXT_ERROR_SYNTAX, "str");
}

static void
test_numbers(void)
{
	Packed a;
	JsonTest__All *m;

	a = text_ok(ALL, 0,
		"i32: 0x1F i64: -0x10 u32: 017 u64: 0X10 s32: -017 s64: 0 f32: 0xFFFFFFFF f64: 0xFFFFFFFFFFFFFFFF "
		"sf32: -2147483648 sf64: -9223372036854775808");
	m = json_test__all__unpack(NULL, a.len, a.bytes);
	test_assert(m->i32 == 31 && m->i64 == -16 && m->u32 == 15 && m->u64 == 16 && m->s32 == -15 &&
	       m->s64 == 0 && m->f32 == 0xFFFFFFFFu && m->f64 == UINT64_MAX &&
	       m->sf32 == INT32_MIN && m->sf64 == INT64_MIN);
	json_test__all__free_unpacked(m, NULL);
	free(a.bytes);

	/* floats: a decimal integer, the forms of float_lit, a suffix, inf and nan in any case */
	{
		static const struct { const char *text; double want; } cases[] = {
			{ "1", 1 }, { "-2", -2 }, { "1.", 1 }, { ".5", 0.5 }, { "-.5", -0.5 }, { "1e3", 1000 },
			{ "1E-2", 0.01 }, { "2.5e+2", 250 }, { "10f", 10 }, { "1.5F", 1.5 }, { "1e1f", 10 },
			{ "0", 0 }, { "0.0", 0 }
		};
		size_t i;

		for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
			char text[64];

			snprintf(text, sizeof text, "dbl: %s", cases[i].text);
			a = text_ok(ALL, 0, text);
			m = json_test__all__unpack(NULL, a.len, a.bytes);
			test_assert(m->dbl == cases[i].want);
			json_test__all__free_unpacked(m, NULL);
			free(a.bytes);
		}
	}
	a = text_ok(ALL, 0, "dbls: [inf, -inf, Infinity, -INFINITY, nan, -NaN, infinity] flt: -Inf");
	m = json_test__all__unpack(NULL, a.len, a.bytes);
	test_assert(m->n_dbls == 7 && isinf(m->dbls[0]) && m->dbls[0] > 0 && isinf(m->dbls[1]) &&
	       m->dbls[1] < 0 && isinf(m->dbls[2]) && isinf(m->dbls[3]) && m->dbls[3] < 0 &&
	       isnan(m->dbls[4]) && isnan(m->dbls[5]) && isinf(m->dbls[6]) && isinf(m->flt) && m->flt < 0);
	json_test__all__free_unpacked(m, NULL);
	free(a.bytes);
	/* too big for a float is infinity */
	a = text_ok(ALL, 0, "flt: 1e39 dbl: 1e999");
	m = json_test__all__unpack(NULL, a.len, a.bytes);
	test_assert(isinf(m->flt) && isinf(m->dbl));
	json_test__all__free_unpacked(m, NULL);
	free(a.bytes);

	/* what is not a number for the field */
	text_error(ALL, 0, "i32: 1.5", PROTOBUF_C_TEXT_ERROR_TYPE, "1.5");
	text_error(ALL, 0, "i32: 10f", PROTOBUF_C_TEXT_ERROR_TYPE, "10f");
	text_error(ALL, 0, "i32: \"1\"", PROTOBUF_C_TEXT_ERROR_TYPE, "\"1\"");
	text_error(ALL, 0, "i32: true", PROTOBUF_C_TEXT_ERROR_TYPE, "true");
	text_error(ALL, 0, "i32: 2147483648", PROTOBUF_C_TEXT_ERROR_RANGE, "2147483648");
	text_error(ALL, 0, "i32: -2147483649", PROTOBUF_C_TEXT_ERROR_RANGE, "2147483649");
	text_error(ALL, 0, "u32: -1", PROTOBUF_C_TEXT_ERROR_RANGE, "1");
	text_error(ALL, 0, "u32: -0", PROTOBUF_C_TEXT_ERROR_RANGE, "0");
	text_error(ALL, 0, "u32: 4294967296", PROTOBUF_C_TEXT_ERROR_RANGE, "4294967296");
	text_error(ALL, 0, "u64: 18446744073709551616", PROTOBUF_C_TEXT_ERROR_RANGE, "18446744073709551616");
	text_error(ALL, 0, "i64: 9223372036854775808", PROTOBUF_C_TEXT_ERROR_RANGE, "9223372036854775808");
	text_error(ALL, 0, "dbl: 0x10", PROTOBUF_C_TEXT_ERROR_TYPE, "0x10");
	text_error(ALL, 0, "dbl: 010", PROTOBUF_C_TEXT_ERROR_TYPE, "010");
	text_error(ALL, 0, "dbl: infx", PROTOBUF_C_TEXT_ERROR_TYPE, "infx");
	text_error(ALL, 0, "dbl: -", PROTOBUF_C_TEXT_ERROR_TYPE, NULL);
	text_error(ALL, 0, "i32: 0x", PROTOBUF_C_TEXT_ERROR_SYNTAX, "0x");
	text_error(ALL, 0, "i32: 09", PROTOBUF_C_TEXT_ERROR_SYNTAX, "09");
	text_error(ALL, 0, "dbl: 012.5", PROTOBUF_C_TEXT_ERROR_SYNTAX, "012.5");
	text_error(ALL, 0, "i32: 1 . 5", PROTOBUF_C_TEXT_ERROR_SYNTAX, ".");
	text_error(ALL, 0, "i32: +1", PROTOBUF_C_TEXT_ERROR_SYNTAX, "+");
}

static void
test_bools_and_enums(void)
{
	static const struct { const char *text; int want; } bools[] = {
		{ "true", 1 }, { "True", 1 }, { "t", 1 }, { "1", 1 }, { "0x1", 1 }, { "01", 1 },
		{ "false", 0 }, { "False", 0 }, { "f", 0 }, { "0", 0 }, { "00", 0 }, { "0x0", 0 }
	};
	size_t i;
	Packed a;
	JsonTest__All *m;

	for (i = 0; i < sizeof bools / sizeof bools[0]; i++) {
		char text[32];

		snprintf(text, sizeof text, "flag: %s", bools[i].text);
		a = text_ok(ALL, 0, text);
		m = json_test__all__unpack(NULL, a.len, a.bytes);
		test_assert(!m->flag == !bools[i].want);
		json_test__all__free_unpacked(m, NULL);
		free(a.bytes);
	}
	text_error(ALL, 0, "flag: 2", PROTOBUF_C_TEXT_ERROR_TYPE, "2");
	text_error(ALL, 0, "flag: yes", PROTOBUF_C_TEXT_ERROR_TYPE, "yes");
	text_error(ALL, 0, "flag: TRUE", PROTOBUF_C_TEXT_ERROR_TYPE, "TRUE");
	text_error(ALL, 0, "flag: -1", PROTOBUF_C_TEXT_ERROR_TYPE, "-");

	/* enums: a name, a number (also an unknown one, in an open enum), a negative one */
	a = text_ok(ALL, 0, "color: GREEN colors: [RED, 2, -3, 77]");
	m = json_test__all__unpack(NULL, a.len, a.bytes);
	test_assert(m->color == JSON_TEST__COLOR__GREEN && m->n_colors == 4 && m->colors[1] == 2 &&
	       (int) m->colors[2] == -3 && (int) m->colors[3] == 77);
	json_test__all__free_unpacked(m, NULL);
	free(a.bytes);
	text_error(ALL, 0, "color: BLUE", PROTOBUF_C_TEXT_ERROR_UNKNOWN_ENUM, "BLUE");
	text_error(ALL, 0, "color: -RED", PROTOBUF_C_TEXT_ERROR_TYPE, "RED");
	text_error(ALL, 0, "color: \"RED\"", PROTOBUF_C_TEXT_ERROR_TYPE, "\"RED\"");
	text_error(ALL, 0, "color: 1.5", PROTOBUF_C_TEXT_ERROR_TYPE, "1.5");
	a = text_ok(ALL, PROTOBUF_C_TEXT_PARSER_IGNORE_UNKNOWN_ENUM_VALUES,
		    "color: BLUE colors: [RED, BLUE]");
	m = json_test__all__unpack(NULL, a.len, a.bytes);
	test_assert(m->color == 0 && m->n_colors == 1);
	json_test__all__free_unpacked(m, NULL);
	free(a.bytes);
}

static void
test_maps_oneofs_duplicates(void)
{
	Packed a;
	JsonTest__All *m;

	/* either of key and value may be left out; the last of equal keys wins */
	a = text_ok(ALL, 0,
		"counts { key: \"x\" value: 1 } counts { value: 5 } counts { key: \"x\" value: 2 } "
		"counts { key: \"\" } counts { key: \"y\" value: 3 } counts [ { key: \"y\" value: 4 } ]");
	m = json_test__all__unpack(NULL, a.len, a.bytes);
	test_assert(m->n_counts == 3);
	{
		int seen_x = 0, seen_empty = 0, seen_y = 0;
		size_t i;

		for (i = 0; i < m->n_counts; i++) {
			if (strcmp(m->counts[i]->key, "x") == 0) {
				test_assert(m->counts[i]->value == 2);
				seen_x++;
			} else if (strcmp(m->counts[i]->key, "") == 0) {
				test_assert(m->counts[i]->value == 0);	/* the last, which has no value */
				seen_empty++;
			} else {
				test_assert(strcmp(m->counts[i]->key, "y") == 0 && m->counts[i]->value == 4);
				seen_y++;
			}
		}
		test_assert(seen_x == 1 && seen_empty == 1 && seen_y == 1);
	}
	json_test__all__free_unpacked(m, NULL);
	free(a.bytes);
	a = text_ok(ALL, 0, "by_id { value { name: \"zero\" } } by_id { key: 0 value { name: \"later\" } }");
	m = json_test__all__unpack(NULL, a.len, a.bytes);
	test_assert(m->n_by_id == 1 && m->by_id[0]->key == 0 && strcmp(m->by_id[0]->value->name, "later") == 0);
	json_test__all__free_unpacked(m, NULL);
	free(a.bytes);

	/* many entries, many of them equal */
	{
		char *big = malloc(200000), *q = big;
		int k;

		for (k = 0; k < 4000; k++)
			q += snprintf(q, 40, "by_id { key: %d value {} } ", k % 1000);
		a = text_ok(ALL, 0, big);
		m = json_test__all__unpack(NULL, a.len, a.bytes);
		test_assert(m->n_by_id == 1000);
		json_test__all__free_unpacked(m, NULL);
		free(a.bytes);
		free(big);
	}

	/* a oneof, once; a field that is not repeated, once */
	a = text_ok(ALL, 0, "text: \"t\"");
	free(a.bytes);
	text_error(ALL, 0, "text: \"t\" big: 1", PROTOBUF_C_TEXT_ERROR_ONEOF, "big");
	text_error(ALL, 0, "nested {} text: \"t\"", PROTOBUF_C_TEXT_ERROR_ONEOF, "text");
	text_error(ALL, 0, "i32: 1 i32: 2", PROTOBUF_C_TEXT_ERROR_DUPLICATE, "i32: 2");
	text_error(ALL, 0, "inner { value: 1 } inner {}", PROTOBUF_C_TEXT_ERROR_DUPLICATE, "inner {}");
	text_error(ALL, 0, "i32: [1]", PROTOBUF_C_TEXT_ERROR_TYPE, "[1]");
	text_error(ALL, 0, "inner [{}]", PROTOBUF_C_TEXT_ERROR_TYPE, "[{}]");
	text_error(ALL, 0, "ints: [1, 2,]", PROTOBUF_C_TEXT_ERROR_SYNTAX, "]");
}

static void
test_errors_and_unknown(void)
{
	Packed a;

	text_error(ALL, 0, "i32 1", PROTOBUF_C_TEXT_ERROR_SYNTAX, "1");
	text_error(ALL, 0, "i32:", PROTOBUF_C_TEXT_ERROR_TYPE, NULL);
	text_error(ALL, 0, "i32: 1 }", PROTOBUF_C_TEXT_ERROR_SYNTAX, "}");
	text_error(ALL, 0, "inner { value: 1", PROTOBUF_C_TEXT_ERROR_SYNTAX, NULL);
	text_error(ALL, 0, "inner { value: 1 >", PROTOBUF_C_TEXT_ERROR_SYNTAX, ">");
	text_error(ALL, 0, "inner < value: 1 }", PROTOBUF_C_TEXT_ERROR_SYNTAX, "}");
	text_error(ALL, 0, "str: \"abc", PROTOBUF_C_TEXT_ERROR_SYNTAX, "\"abc");
	text_error(ALL, 0, "str: \"a\nb\"", PROTOBUF_C_TEXT_ERROR_SYNTAX, "\"a");
	text_error(ALL, 0, "str: \"\\q\"", PROTOBUF_C_TEXT_ERROR_SYNTAX, "\\q");
	text_error(ALL, 0, "str: \"\\xg\"", PROTOBUF_C_TEXT_ERROR_SYNTAX, "\\xg");
	text_error(ALL, 0, "str: \"\\u12\"", PROTOBUF_C_TEXT_ERROR_SYNTAX, "\\u12");
	text_error(ALL, 0, "str: \"\\ud800\"", PROTOBUF_C_TEXT_ERROR_SYNTAX, "\\ud800");
	text_error(ALL, 0, "str: \"\\400\"", PROTOBUF_C_TEXT_ERROR_SYNTAX, "\\400");
	text_error(ALL, 0, "str: 5", PROTOBUF_C_TEXT_ERROR_TYPE, "5");
	text_error(ALL, 0, "str: foo", PROTOBUF_C_TEXT_ERROR_TYPE, "foo");
	text_error(ALL, 0, "str: \"a\\000b\"", PROTOBUF_C_TEXT_ERROR_UTF8, "\"a");
	text_error(ALL, 0, "str: \"\\377\"", PROTOBUF_C_TEXT_ERROR_UTF8, "\"\\377");
	text_error(ALL, 0, "str: \"\\xc3\"", PROTOBUF_C_TEXT_ERROR_UTF8, "\"\\xc3");
	text_error(ALL, 0, "@", PROTOBUF_C_TEXT_ERROR_SYNTAX, "@");
	text_error(ALL, 0, "i32: 1\n  str: \"x\"; ; z", PROTOBUF_C_TEXT_ERROR_SYNTAX, "; z");
	text_error(ALL, 0, "inner {\n  name: \"n\"\n  bogus: 1\n}", PROTOBUF_C_TEXT_ERROR_UNKNOWN_FIELD, "bogus");
	text_error(ALL, 0, "i32: 1 InnerOnly: 2", PROTOBUF_C_TEXT_ERROR_UNKNOWN_FIELD, "InnerOnly");
	text_error(ALL, 0, "I32: 1", PROTOBUF_C_TEXT_ERROR_UNKNOWN_FIELD, "I32");
	text_error(ALL, 0, "snakeCaseName: \"x\"", PROTOBUF_C_TEXT_ERROR_UNKNOWN_FIELD, "snakeCaseName");
	text_error(ALL, 0, "[foo.ext]: 1", PROTOBUF_C_TEXT_ERROR_UNSUPPORTED, "[foo");
	text_error(ALL, 0, "[ foo . ext ] { }", PROTOBUF_C_TEXT_ERROR_UNSUPPORTED, "[ foo");
	text_error(ALL, 0, "[foo { ]: 1", PROTOBUF_C_TEXT_ERROR_SYNTAX, "[foo");

	/* skipping what is not known, which must still be valid */
	a = text_ok(ALL, PROTOBUF_C_TEXT_PARSER_IGNORE_UNKNOWN_FIELDS,
		"zero: 0 i32: 3 one: \"s\" \"t\" two: [1, 2, 3] three { a: 1 b { c: [x, y] } d: <e: -1> }\n"
		"four [ {a: 1}, <b: 2> ] [ext.x]: 5 [type.googleapis.com/x.Y] { z: 1 } five: -inf six: -0x10;\n"
		"seven: [] str: \"kept\"");
	{
		JsonTest__All *m = json_test__all__unpack(NULL, a.len, a.bytes);

		test_assert(m->i32 == 3 && strcmp(m->str, "kept") == 0);
		json_test__all__free_unpacked(m, NULL);
	}
	free(a.bytes);
	text_error(ALL, PROTOBUF_C_TEXT_PARSER_IGNORE_UNKNOWN_FIELDS, "unk { a: 1", PROTOBUF_C_TEXT_ERROR_SYNTAX, NULL);
	text_error(ALL, PROTOBUF_C_TEXT_PARSER_IGNORE_UNKNOWN_FIELDS, "unk: [1 2]", PROTOBUF_C_TEXT_ERROR_SYNTAX, "2");
}

static void
test_proto2(void)
{
	const ProtobufCMessageDescriptor *d = &json_test2__req__descriptor;
	Packed a;
	JsonTest2__Req *m;

	a = text_ok(d, 0, "a: 1 mode: ON text: \"t\" modes: [ON, 0]");
	m = json_test2__req__unpack(NULL, a.len, a.bytes);
	test_assert(m->a == 1 && m->has_mode && m->mode == JSON_TEST2__MODE__ON && strcmp(m->text, "t") == 0 &&
	       m->n_modes == 2);
	json_test2__req__free_unpacked(m, NULL);
	free(a.bytes);
	/* a required field */
	text_error(d, 0, "mode: ON", PROTOBUF_C_TEXT_ERROR_REQUIRED, NULL);
	a = text_ok(d, PROTOBUF_C_TEXT_PARSER_ALLOW_PARTIAL, "mode: ON");
	free(a.bytes);
	/* a closed enum has no number that it does not have */
	text_error(d, 0, "a: 1 mode: 5", PROTOBUF_C_TEXT_ERROR_UNKNOWN_ENUM, "5");
	a = text_ok(d, PROTOBUF_C_TEXT_PARSER_IGNORE_UNKNOWN_ENUM_VALUES, "a: 1 mode: 5");
	m = json_test2__req__unpack(NULL, a.len, a.bytes);
	test_assert(!m->has_mode);
	json_test2__req__free_unpacked(m, NULL);
	free(a.bytes);
}

static void
test_limits_and_abort(void)
{
	ProtobufCTextParserOptions o = PROTOBUF_C_TEXT_PARSER_OPTIONS_INIT;
	ProtobufCTextParser *r;
	Packed p;

	memset(&p, 0, sizeof p);
	o.descriptor = ALL;
	o.on_message = keep_packed;
	o.user_data = &p;
	o.max_size = 20;
	r = protobuf_c_text_parser_new(&o);
	test_assert(protobuf_c_text_parser_feed(r, "i32: 1 ", 7));
	test_assert(!protobuf_c_text_parser_feed(r, "str: \"0123456789abcdef\"", 23));
	test_assert(protobuf_c_text_parser_error(r)->code == PROTOBUF_C_TEXT_ERROR_TOO_LARGE);
	test_assert(!protobuf_c_text_parser_finish(r));
	protobuf_c_text_parser_free(r);

	/* depth */
	{
		char text[512];
		size_t n = 0;
		int i;

		memset(&p, 0, sizeof p);
		o.max_size = 0;
		o.max_depth = 3;
		o.flags = PROTOBUF_C_TEXT_PARSER_IGNORE_UNKNOWN_FIELDS;
		r = protobuf_c_text_parser_new(&o);
		for (i = 0; i < 5; i++)
			n += (size_t) snprintf(text + n, sizeof text - n, "zz { ");
		test_assert(protobuf_c_text_parser_feed(r, text, n));
		test_assert(!protobuf_c_text_parser_finish(r));
		test_assert(protobuf_c_text_parser_error(r)->code == PROTOBUF_C_TEXT_ERROR_TOO_DEEP);
		protobuf_c_text_parser_free(r);
	}
	/* the callback stops; the parser is done after finish */
	memset(&p, 0, sizeof p);
	p.stop = 1;
	o.max_depth = 0;
	o.flags = 0;
	r = protobuf_c_text_parser_new(&o);
	test_assert(protobuf_c_text_parser_feed(r, "i32: 1", 6));
	test_assert(!protobuf_c_text_parser_finish(r));
	test_assert(protobuf_c_text_parser_error(r)->code == PROTOBUF_C_TEXT_ERROR_ABORTED && p.calls == 1);
	test_assert(!protobuf_c_text_parser_feed(r, "x", 1));
	protobuf_c_text_parser_free(r);
	o.on_message = NULL;
	test_assert(protobuf_c_text_parser_new(&o) == NULL);
	test_assert(protobuf_c_text_parser_new(NULL) == NULL);
	protobuf_c_text_parser_free(NULL);

	/* the one-call form */
	{
		ProtobufCTextParserOptions o2 = PROTOBUF_C_TEXT_PARSER_OPTIONS_INIT;
		ProtobufCTextError err;

		memset(&p, 0, sizeof p);
		o2.descriptor = ALL;
		o2.on_message = keep_packed;
		o2.user_data = &p;
		test_assert(protobuf_c_text_parse(&o2, "i32: 5", 6, &err) && p.calls == 1 && err.code == 0);
		test_assert(!protobuf_c_text_parse(&o2, "i32: x", 6, &err) && err.code == PROTOBUF_C_TEXT_ERROR_TYPE);
		test_assert(!protobuf_c_text_parse(NULL, "", 0, &err));
		free(p.bytes);
	}
}

/* ---- writing ---- */

static void
test_print(void)
{
	JsonTest__All all = JSON_TEST__ALL__INIT;
	JsonTest__Inner inner = JSON_TEST__INNER__INIT;
	int32_t ints[3] = { 1, -2, 3 };
	char *strs[2] = { "a", "b\n" };
	JsonTest__Color colors[2] = { JSON_TEST__COLOR__RED, (JsonTest__Color) 9 };
	JsonTest__All__CountsEntry c1 = JSON_TEST__ALL__COUNTS_ENTRY__INIT,
		c2 = JSON_TEST__ALL__COUNTS_ENTRY__INIT;
	JsonTest__All__CountsEntry *map_order[2] = { &c1, &c2 };
	JsonTest__Inner *inners[2] = { &inner, &inner };

	EXPECT_TEXT(&all, 0, "");
	EXPECT_TEXT(&all, PROTOBUF_C_TEXT_PRINT_SINGLE_LINE, "");
	all.i32 = -5;
	all.u64 = UINT64_MAX;
	all.flag = 1;
	all.dbl = 0.1;
	all.flt = 1e30f;
	all.str = "a\"b'c\\d\n\t\x01\x7f\xc3\xa9";
	all.color = JSON_TEST__COLOR__GREEN;
	all.data.len = 3;
	all.data.data = (uint8_t *) "\0\"\xff";
	EXPECT_TEXT(&all, 0,
		"i32: -5\n"
		"u64: 18446744073709551615\n"
		"flt: 1e+30\n"
		"dbl: 0.1\n"
		"flag: true\n"
		"str: \"a\\\"b\\'c\\\\d\\n\\t\\001\\177\\303\\251\"\n"
		"data: \"\\000\\\"\\377\"\n"
		"color: GREEN\n");
	EXPECT_TEXT(&all, PROTOBUF_C_TEXT_PRINT_UTF8 | PROTOBUF_C_TEXT_PRINT_SINGLE_LINE,
		"i32: -5 u64: 18446744073709551615 flt: 1e+30 dbl: 0.1 flag: true "
		"str: \"a\\\"b\\'c\\\\d\\n\\t\\001\\177\xc3\xa9\" data: \"\\000\\\"\\377\" color: GREEN");
	/* an enum number that has no name, repeated fields, messages */
	memset(&all, 0, sizeof all);
	all.base.descriptor = ALL;
	all.n_ints = 3;
	all.ints = ints;
	all.n_strs = 2;
	all.strs = strs;
	all.n_colors = 2;
	all.colors = colors;
	inner.name = "n";
	inner.value = 7;
	all.inner = &inner;
	all.n_inners = 2;
	all.inners = inners;
	EXPECT_TEXT(&all, 0,
		"inner {\n  name: \"n\"\n  value: 7\n}\n"
		"ints: 1\nints: -2\nints: 3\n"
		"strs: \"a\"\nstrs: \"b\\n\"\n"
		"inners {\n  name: \"n\"\n  value: 7\n}\n"
		"inners {\n  name: \"n\"\n  value: 7\n}\n"
		"colors: RED\ncolors: 9\n");
	EXPECT_TEXT(&all, PROTOBUF_C_TEXT_PRINT_LIST_SYNTAX | PROTOBUF_C_TEXT_PRINT_SINGLE_LINE,
		"inner { name: \"n\" value: 7 } ints: [1, -2, 3] strs: [\"a\", \"b\\n\"] "
		"inners { name: \"n\" value: 7 } inners { name: \"n\" value: 7 } colors: [RED, 9]");
	/* maps: in the order of the message, or by key */
	c1.key = "b";
	c1.value = 2;
	c2.key = "a";
	c2.value = 1;
	memset(&all, 0, sizeof all);
	all.base.descriptor = ALL;
	all.n_counts = 2;
	all.counts = map_order;
	EXPECT_TEXT(&all, PROTOBUF_C_TEXT_PRINT_SINGLE_LINE,
		"counts { key: \"b\" value: 2 } counts { key: \"a\" value: 1 }");
	EXPECT_TEXT(&all, PROTOBUF_C_TEXT_PRINT_SINGLE_LINE | PROTOBUF_C_TEXT_PRINT_SORT_MAPS,
		"counts { key: \"a\" value: 1 } counts { key: \"b\" value: 2 }");
	/* defaults, on request */
	{
		JsonTest__Inner z = JSON_TEST__INNER__INIT;

		EXPECT_TEXT(&z, 0, "");
		EXPECT_TEXT(&z, PROTOBUF_C_TEXT_PRINT_EMIT_DEFAULTS, "name: \"\"\nvalue: 0\n");
	}
	/* a string that is not UTF-8 cannot be written */
	{
		uint8_t pad[16];
		ProtobufCBufferSimple out = PROTOBUF_C_BUFFER_SIMPLE_INIT(pad);

		memset(&all, 0, sizeof all);
		all.base.descriptor = ALL;
		all.str = "bad \xff";
		test_assert(!protobuf_c_text_print(&all.base, (ProtobufCBuffer *) &out, NULL));
		PROTOBUF_C_BUFFER_SIMPLE_CLEAR(&out);
	}
}

/* Whatever we write, we read back, whichever way it is written. */
static void
test_roundtrip(void)
{
	static const unsigned modes[] = {
		0,
		PROTOBUF_C_TEXT_PRINT_SINGLE_LINE,
		PROTOBUF_C_TEXT_PRINT_UTF8 | PROTOBUF_C_TEXT_PRINT_LIST_SYNTAX,
		PROTOBUF_C_TEXT_PRINT_EMIT_DEFAULTS | PROTOBUF_C_TEXT_PRINT_SORT_MAPS,
		PROTOBUF_C_TEXT_PRINT_SINGLE_LINE | PROTOBUF_C_TEXT_PRINT_LIST_SYNTAX | PROTOBUF_C_TEXT_PRINT_UTF8
	};
	Packed j = from_json(ALL, big_json);
	JsonTest__All *m = json_test__all__unpack(NULL, j.len, j.bytes);
	size_t k;

	for (k = 0; k < sizeof modes / sizeof modes[0]; k++) {
		char *text = text_of(&m->base, modes[k]), *again;
		Packed back = text_ok(ALL, 0, text);
		JsonTest__All *m2;

		if (!(modes[k] & PROTOBUF_C_TEXT_PRINT_SORT_MAPS)) {
			SAME_BYTES(back, j);
		} else {
			/* the maps are in another order: the same message */
			test_assert(back.len == j.len);
		}
		m2 = json_test__all__unpack(NULL, back.len, back.bytes);
		again = text_of(&m2->base, modes[k]);
		test_assert(strcmp(again, text) == 0);	/* and writing that gives the same text */
		free(again);
		json_test__all__free_unpacked(m2, NULL);
		free(back.bytes);
		free(text);
	}
	json_test__all__free_unpacked(m, NULL);
	free(j.bytes);
}

/* ---- secure mode: the parser gives back only zeroes ---- */

typedef struct {
	long live, freed_blocks, freed_nonzero;
} Checker;

typedef struct {
	size_t size, pad;
} Hdr;

static void *
chk_alloc(void *data, size_t size)
{
	Checker *k = data;
	Hdr *h = malloc(sizeof *h + size);

	h->size = size;
	memset(h + 1, 0xA5, size);
	k->live++;
	return h + 1;
}

static void
chk_free(void *data, void *p)
{
	Checker *k = data;
	Hdr *h = (Hdr *) p - 1;
	size_t i;
	int nonzero = 0;

	for (i = 0; i < h->size; i++)
		if (((unsigned char *) p)[i] != 0)
			nonzero = 1;
	k->freed_nonzero += nonzero;
	k->freed_blocks++;
	k->live--;
	free(h);
}

typedef struct {
	const JsonTest__Secret *msg;
	const char *password;
	const uint8_t *key;
	int seen;
} Spy;

static protobuf_c_boolean
spy_cb(const ProtobufCMessage *m, void *data)
{
	Spy *s = data;
	const JsonTest__Secret *sec = (const JsonTest__Secret *) m;

	test_assert(strcmp(sec->user, "alice") == 0 && strcmp(sec->password, "hunter2hunter2") == 0);
	test_assert(sec->key.len == 13 && memcmp(sec->key.data, "secretkey1234", 13) == 0);
	s->msg = sec;
	s->password = sec->password;
	s->key = sec->key.data;
	s->seen++;
	return 1;
}

static int
run_secure(unsigned flags, size_t chunk, Checker *k)
{
	static const char text[] =
		"user: \"alice\" password: \"hunter2hunter2\" key: \"secretkey1234\"";
	ProtobufCAllocator a = { chk_alloc, chk_free, k };
	ProtobufCTextParserOptions o = PROTOBUF_C_TEXT_PARSER_OPTIONS_INIT;
	ProtobufCTextParser *r;
	Spy spy = { 0 };
	size_t i, len = sizeof text - 1;
	unsigned char zero[64] = { 0 };
	int wiped;

	o.descriptor = &json_test__secret__descriptor;
	o.on_message = spy_cb;
	o.user_data = &spy;
	o.flags = flags;
	o.allocator = &a;
	r = protobuf_c_text_parser_new(&o);
	test_assert(r != NULL);
	for (i = 0; i < len; i += chunk)
		test_assert(protobuf_c_text_parser_feed(r, text + i, len - i < chunk ? len - i : chunk));
	test_assert(protobuf_c_text_parser_finish(r) && spy.seen == 1);
	wiped = memcmp(spy.password, zero, 14) == 0 && memcmp(spy.key, zero, 13) == 0 &&
		memcmp(spy.msg, zero, sizeof *spy.msg) == 0;
	protobuf_c_text_parser_free(r);
	test_assert(k->live == 0);
	return wiped;
}

static void
test_secure(void)
{
	Checker k;

	memset(&k, 0, sizeof k);
	test_assert(!run_secure(0, 1000, &k));
	test_assert(k.freed_nonzero > 0);
	memset(&k, 0, sizeof k);
	test_assert(run_secure(PROTOBUF_C_TEXT_PARSER_SECURE, 1000, &k));
	test_assert(k.freed_blocks > 0 && k.freed_nonzero == 0);
	memset(&k, 0, sizeof k);
	test_assert(run_secure(PROTOBUF_C_TEXT_PARSER_SECURE, 5, &k));
	test_assert(k.freed_nonzero == 0);
	/* also when the text is bad and there is a lot of it */
	{
		ProtobufCAllocator a = { chk_alloc, chk_free, &k };
		ProtobufCTextParserOptions o = PROTOBUF_C_TEXT_PARSER_OPTIONS_INIT;
		ProtobufCTextParser *r;
		Packed p;
		char *big = malloc(80000), *q = big;
		int i;

		memset(&k, 0, sizeof k);
		memset(&p, 0, sizeof p);
		o.descriptor = ALL;
		o.on_message = keep_packed;
		o.user_data = &p;
		o.flags = PROTOBUF_C_TEXT_PARSER_SECURE;
		o.allocator = &a;
		r = protobuf_c_text_parser_new(&o);
		for (i = 0; i < 3000; i++)
			q += snprintf(q, 40, "strs: \"password-%d\" ", i);
		q += snprintf(q, 20, "i32: oops");
		test_assert(protobuf_c_text_parser_feed(r, big, (size_t) (q - big)));
		test_assert(!protobuf_c_text_parser_finish(r));
		protobuf_c_text_parser_free(r);
		test_assert(k.live == 0 && k.freed_nonzero == 0);
		free(big);
	}
}

/* ---- noise ---- */

static void
test_fuzz(void)
{
	static const char *seeds[] = { big_text };
	unsigned long seed = 88172645463325252ul;
	const char *env = getenv("TEXT_FUZZ_ITERATIONS");
	int it, iterations = env != NULL ? atoi(env) : 3000;

	for (it = 0; it < iterations; it++) {
		const char *src = seeds[0];
		size_t n = strlen(src), pos;
		char *t = malloc(n + 8);
		int k, ok;
		Packed p;
		ProtobufCTextError err;

		memcpy(t, src, n + 1);
		for (k = 1 + it % 5; k > 0; k--) {
			seed ^= seed << 13;
			seed ^= seed >> 7;
			seed ^= seed << 17;
			pos = n > 0 ? (size_t) (seed % n) : 0;
			switch ((seed >> 40) % 5) {
			case 0: t[pos] = (char) (seed >> 20); break;
			case 1: t[pos] = "{}[]\";:,<>-.#' \\x0f"[(seed >> 16) % 19]; break;
			case 2: if (n > 1) { memmove(t + pos, t + pos + 1, n - pos); n--; } break;
			case 3: n = pos; t[n] = '\0'; break;
			default: if (pos > 0) { memmove(t + pos - 1, t + pos, n - pos + 1); n--; } break;
			}
		}
		t[n] = '\0';
		snprintf(ctx, sizeof ctx, "fuzz %d", it);
		ok = read_with(ALL, (unsigned) (it % 4), t, 1 + (size_t) (it % 13), &p, &err, NULL);
		if (ok) {
			/* what we read, we can write, and read the same */
			JsonTest__All *m = json_test__all__unpack(NULL, p.len, p.bytes);
			char *w;
			Packed q;

			test_assert(m != NULL);
			w = text_of(&m->base, (unsigned) (it % 3) | PROTOBUF_C_TEXT_PRINT_UTF8);
			test_assert(read_with(ALL, 0, w, 0, &q, NULL, NULL));
			test_assert(q.len == p.len && memcmp(q.bytes, p.bytes, p.len) == 0);
			free(q.bytes);
			free(w);
			json_test__all__free_unpacked(m, NULL);
			free(p.bytes);
		} else {
			test_assert(err.code != PROTOBUF_C_TEXT_ERROR_NONE && err.line >= 1 && err.column >= 1 &&
			       err.offset <= n && err.message[0] != '\0' && p.calls == 0);
		}
		free(t);
	}
}

/* non-finite numbers, the secure flag, and maps sorted by every sort of key */
static void
test_print_more(void)
{
	JsonTest__All all = JSON_TEST__ALL__INIT;
	JsonTest__Inner in1 = JSON_TEST__INNER__INIT;
	JsonTest__All__ByIdEntry b1 = JSON_TEST__ALL__BY_ID_ENTRY__INIT,
		b2 = JSON_TEST__ALL__BY_ID_ENTRY__INIT,
		b3 = JSON_TEST__ALL__BY_ID_ENTRY__INIT;
	JsonTest__All__ByIdEntry *by_id[3] = { &b1, &b2, &b3 };
	JsonTest__All__FlagsEntry f1 = JSON_TEST__ALL__FLAGS_ENTRY__INIT,
		f2 = JSON_TEST__ALL__FLAGS_ENTRY__INIT;
	JsonTest__All__FlagsEntry *flags[2] = { &f1, &f2 };
	double dbls[3] = { 0.0 / 0.0, 1.0 / 0.0, -1.0 / 0.0 };

	all.flt = (float) (1.0 / 0.0);
	all.dbl = -1.0 / 0.0;
	all.n_dbls = 3;
	all.dbls = dbls;
	EXPECT_TEXT(&all, PROTOBUF_C_TEXT_PRINT_SINGLE_LINE,
		"flt: inf dbl: -inf dbls: nan dbls: inf dbls: -inf");
	/* the secure flag changes nothing in the text */
	EXPECT_TEXT(&all, PROTOBUF_C_TEXT_PRINT_SINGLE_LINE | PROTOBUF_C_TEXT_PRINT_SECURE,
		"flt: inf dbl: -inf dbls: nan dbls: inf dbls: -inf");

	memset(&all, 0, sizeof all);
	all.base.descriptor = ALL;
	b1.key = 5; b1.value = &in1;
	b2.key = -2; b2.value = &in1;
	b3.key = 9; b3.value = NULL;
	all.n_by_id = 3;
	all.by_id = by_id;
	f1.key = 1; f1.value = "t";
	f2.key = 0; f2.value = "f";
	all.n_flags = 2;
	all.flags = flags;
	EXPECT_TEXT(&all, PROTOBUF_C_TEXT_PRINT_SINGLE_LINE | PROTOBUF_C_TEXT_PRINT_SORT_MAPS,
		"by_id { key: -2 value {} } by_id { key: 5 value {} } by_id { key: 9 } "
		"flags { value: \"f\" } flags { key: true value: \"t\" }");
	EXPECT_TEXT(&all, PROTOBUF_C_TEXT_PRINT_SINGLE_LINE | PROTOBUF_C_TEXT_PRINT_SORT_MAPS |
			  PROTOBUF_C_TEXT_PRINT_SECURE,
		"by_id { key: -2 value {} } by_id { key: 5 value {} } by_id { key: 9 } "
		"flags { value: \"f\" } flags { key: true value: \"t\" }");
}

/* a selected oneof string is written, though it is the field's default */
static void
test_print_oneof_at_default(void)
{
	JsonTest__All all = JSON_TEST__ALL__INIT;

	all.choice_case = JSON_TEST__ALL__CHOICE_TEXT;
	all.text = (char *) protobuf_c_empty_string;
	EXPECT_TEXT(&all, PROTOBUF_C_TEXT_PRINT_SINGLE_LINE, "text: \"\"");
	{
		uint8_t pad[32];
		ProtobufCBufferSimple out = PROTOBUF_C_BUFFER_SIMPLE_INIT(pad);

		test_assert(protobuf_c_json_print(&all.base, (ProtobufCBuffer *) &out, NULL));
		test_assert(out.len == 11 && memcmp(out.data, "{\"text\":\"\"}", 11) == 0);
		PROTOBUF_C_BUFFER_SIMPLE_CLEAR(&out);
	}
}

int
main(void)
{
	test_same_as_json();
	test_syntax();
	test_numbers();
	test_bools_and_enums();
	test_maps_oneofs_duplicates();
	test_errors_and_unknown();
	test_proto2();
	test_limits_and_abort();
	test_print();
	test_print_more();
	test_print_oneof_at_default();
	test_roundtrip();
	test_secure();
	test_fuzz();
	puts("text: ok");
	return 0;
}
