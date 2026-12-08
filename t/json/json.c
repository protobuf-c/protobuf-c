/*
 * Tests for the streaming JSON parser (protobuf-c-json.h).
 */

#include "t/test-assert.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* what the tests call a pretty write: a bit of the test flags, which the helpers turn into the format */
#define TEST_PRETTY (1u << 31)
#define TEST_FRACTURED (1u << 30)
#define TEST_NARROW (1u << 29)	/* with TEST_FRACTURED: 40 columns, table segments */

#include <protobuf-c/protobuf-c-json.h>
#include "t/json/json.pb-c.h"
#include "t/test-optimized.pb-c.h"
#include "t/json/json-proto2.pb-c.h"

#define ALL_DESC	(&json_test__all__descriptor)

/* ---- collecting what the parser says ---- */

typedef struct {
	int n;
	ProtobufCMessage *msgs[64];	/* copies, ours */
	int stop_after;			/* callback returns false at this count */
} Collect;

static protobuf_c_boolean
collect_cb(const ProtobufCMessage *m, void *user_data)
{
	Collect *c = user_data;
	size_t len = protobuf_c_message_get_packed_size(m);
	uint8_t *buf = malloc(len ? len : 1);

	test_assert(c->n < 64);
	protobuf_c_message_pack(m, buf);
	c->msgs[c->n] = protobuf_c_message_unpack(m->descriptor, NULL, len, buf);
	test_assert(c->msgs[c->n] != NULL);
	free(buf);
	c->n++;
	return !(c->stop_after && c->n >= c->stop_after);
}

static void
collect_clear(Collect *c)
{
	int i;

	for (i = 0; i < c->n; i++)
		protobuf_c_message_free_unpacked(c->msgs[i], NULL);
	memset(c, 0, sizeof *c);
}

/*
 * Read `text` in pieces of `chunk` bytes (0: all at once). Returns true if
 * everything was accepted; `err` gets the parser's error.
 */
static int
read_text(const ProtobufCMessageDescriptor *desc, unsigned flags,
	  const char *text, size_t len, size_t chunk, Collect *c,
	  ProtobufCJsonError *err)
{
	ProtobufCJsonParserOptions o = PROTOBUF_C_JSON_PARSER_OPTIONS_INIT;
	ProtobufCJsonParser *r;
	size_t i;
	int ok = 1;

	o.descriptor = desc;
	o.on_message = collect_cb;
	o.user_data = c;
	o.flags = flags;
	r = protobuf_c_json_parser_new(&o);
	test_assert(r != NULL);
	if (chunk == 0)
		chunk = len ? len : 1;
	for (i = 0; ok && i < len; i += chunk)
		ok = protobuf_c_json_parser_feed(r, text + i,
						 len - i < chunk ? len - i : chunk);
	if (ok)
		ok = protobuf_c_json_parser_finish(r);
	if (err != NULL)
		*err = *protobuf_c_json_parser_error(r);
	test_assert(ok == (protobuf_c_json_parser_error(r)->code ==
		      PROTOBUF_C_JSON_ERROR_NONE));
	protobuf_c_json_parser_free(r);
	return ok;
}

/* The same bytes for any way of cutting the input up. */
static void
expect_ok_same_for_all_chunks(const ProtobufCMessageDescriptor *desc,
			      unsigned flags, const char *text, int n_msgs,
			      Collect *whole)
{
	static const size_t chunks[] = { 1, 2, 3, 7, 64 };
	size_t k;
	int i;

	memset(whole, 0, sizeof *whole);
	test_assert(read_text(desc, flags, text, strlen(text), 0, whole, NULL));
	test_assert(whole->n == n_msgs);
	for (k = 0; k < sizeof chunks / sizeof chunks[0]; k++) {
		Collect c;

		memset(&c, 0, sizeof c);
		test_assert(read_text(desc, flags, text, strlen(text), chunks[k], &c, NULL));
		test_assert(c.n == n_msgs);
		for (i = 0; i < n_msgs; i++) {
			size_t la = protobuf_c_message_get_packed_size(whole->msgs[i]);
			size_t lb = protobuf_c_message_get_packed_size(c.msgs[i]);
			uint8_t *a = malloc(la + 1), *b = malloc(lb + 1);

			protobuf_c_message_pack(whole->msgs[i], a);
			protobuf_c_message_pack(c.msgs[i], b);
			test_assert(la == lb && memcmp(a, b, la) == 0);
			free(a);
			free(b);
		}
		collect_clear(&c);
	}
}

/* The text is a string literal (or several): its length comes from sizeof. */
#define READ_CH(desc, flags, chunk, c, err, ...) \
	read_text(desc, flags, "" __VA_ARGS__, sizeof("" __VA_ARGS__) - 1, chunk, c, err)

static ProtobufCJsonErrorCode
error_of(const char *text, unsigned flags)
{
	Collect c;
	ProtobufCJsonError err;
	int ok;

	memset(&c, 0, sizeof c);
	ok = read_text(ALL_DESC, flags, text, strlen(text), 0, &c, &err);
	test_assert(!ok);
	collect_clear(&c);
	/* and the same when it arrives a byte at a time */
	{
		ProtobufCJsonError err1;

		ok = read_text(ALL_DESC, flags, text, strlen(text), 1, &c, &err1);
		test_assert(!ok && err1.code == err.code && err1.offset == err.offset);
		collect_clear(&c);
	}
	return err.code;
}

/* ---- tests ---- */

static void
test_scalars(void)
{
	static const char text[] =
		"{\"i32\": 5, \"i64\": \"-9223372036854775808\","
		" \"u32\": \"4294967295\", \"u64\": 18446744073709551615,"
		" \"s32\": -3, \"s64\": 1e3, \"f32\": 7.0,"
		" \"f64\": \"12345678901234567890\", \"sf32\": -2147483648,"
		" \"sf64\": 9007199254740993, \"flt\": 1.5, \"dbl\": \"-Infinity\","
		" \"flag\": true, \"str\": \"h\\u00e9llo \\ud83d\\ude00 \\\"q\\\"\\n\","
		" \"data\": \"AQID\", \"color\": \"GREEN\","
		" \"snakeCaseName\": \"camel\", \"customName\": \"custom\"}";
	Collect c;
	JsonTest__All *m;

	expect_ok_same_for_all_chunks(ALL_DESC, 0, text, 1, &c);
	m = (JsonTest__All *) c.msgs[0];
	test_assert(m->i32 == 5);
	test_assert(m->i64 == INT64_MIN);
	test_assert(m->u32 == 4294967295u);
	test_assert(m->u64 == UINT64_MAX);
	test_assert(m->s32 == -3);
	test_assert(m->s64 == 1000);
	test_assert(m->f32 == 7);
	test_assert(m->f64 == 12345678901234567890ull);
	test_assert(m->sf32 == INT32_MIN);
	test_assert(m->sf64 == 9007199254740993LL);
	test_assert(m->flt == 1.5f);
	test_assert(isinf(m->dbl) && m->dbl < 0);
	test_assert(m->flag);
	test_assert(strcmp(m->str, "h\xc3\xa9llo \xf0\x9f\x98\x80 \"q\"\n") == 0);
	test_assert(m->data.len == 3 && memcmp(m->data.data, "\1\2\3", 3) == 0);
	test_assert(m->color == JSON_TEST__COLOR__GREEN);
	test_assert(strcmp(m->snake_case_name, "camel") == 0);
	test_assert(strcmp(m->renamed, "custom") == 0);
	collect_clear(&c);

	/* escapes in a name, in a string, and in a map key, with the input cut at every
	 * place (the lexer tells the builder whether a string had a backslash, and that
	 * is known only when the string ends) */
	{
		static const char escaped[] =
			"{\"s\\u006eake\\u0043ase\\u004eame\":\"a\\u0062c\","
			"\"str\":\"plain\",\"counts\":{\"k\\u0031\":1,\"k2\":2},"
			"\"strs\":[\"x\\ty\",\"z\"]}";

		expect_ok_same_for_all_chunks(ALL_DESC, 0, escaped, 1, &c);
		m = (JsonTest__All *) c.msgs[0];
		test_assert(strcmp(m->snake_case_name, "abc") == 0);
		test_assert(strcmp(m->str, "plain") == 0);
		test_assert(m->n_counts == 2 && strcmp(m->counts[0]->key, "k1") == 0 &&
			    strcmp(m->counts[1]->key, "k2") == 0);
		test_assert(m->n_strs == 2 && strcmp(m->strs[0], "x\ty") == 0 && strcmp(m->strs[1], "z") == 0);
		collect_clear(&c);
	}

	/* the names as written in the .proto work too, so does null */
	test_assert(READ_CH(ALL_DESC, 0, 0, &c, NULL, "{\"snake_case_name\":\"snake\",\"i32\":null,\"str\":null,\"inner\":null}"));
	m = (JsonTest__All *) c.msgs[0];
	test_assert(strcmp(m->snake_case_name, "snake") == 0);
	test_assert(m->i32 == 0 && m->inner == NULL);
	collect_clear(&c);
}

/* The numbers in an array are summed by the lexer as it goes: they have to be the
 * same as strtod() and strtol() make of them, however the input is cut. */
static void
test_number_values(void)
{
	uint64_t seed = 12345;
	int round;

#define RND(n) (seed = seed * 6364136223846793005ULL + 1442695040888963407ULL, (unsigned) (seed >> 33) % (n))
	for (round = 0; round < 40; round++) {
		char text[4096], *t = text;
		char dtext[24][64];
		long itext[24];
		Collect c;
		JsonTest__All *m;
		int i, nd = 24, ni = 24;

		t += sprintf(t, "{\"dbls\":[");
		for (i = 0; i < nd; i++) {
			char *d = dtext[i];
			int k, n;

			if (RND(2))
				*d++ = '-';
			n = 1 + (int) RND(round % 2 ? 20 : 8);
			if (RND(5) == 0) {
				*d++ = '0';
			} else {
				*d++ = (char) ('1' + RND(9));
				for (k = 1; k < n; k++)
					*d++ = (char) ('0' + RND(10));
			}
			if (RND(3)) {
				*d++ = '.';
				if (RND(4) == 0)
					for (k = RND(5); k > 0; k--)
						*d++ = '0';
				n = 1 + (int) RND(round % 2 ? 22 : 9);
				for (k = 0; k < n; k++)
					*d++ = (char) ('0' + RND(10));
			}
			if (RND(3) == 0)
				d += sprintf(d, "%c%+d", RND(2) ? 'e' : 'E', (int) RND(70) - 35);
			*d = '\0';
			t += sprintf(t, "%s%s", i ? "," : "", dtext[i]);
		}
		t += sprintf(t, "],\"ints\":[");
		for (i = 0; i < ni; i++) {
			itext[i] = (long) RND(2000000000u) - 1000000000L;
			if (RND(6) == 0)
				itext[i] = 0;
			t += sprintf(t, "%s%ld", i ? "," : "", itext[i]);
		}
		t += sprintf(t, "]}");
		expect_ok_same_for_all_chunks(ALL_DESC, 0, text, 1, &c);
		m = (JsonTest__All *) c.msgs[0];
		test_assert(m->n_dbls == (size_t) nd && m->n_ints == (size_t) ni);
		for (i = 0; i < nd; i++) {
			double want = strtod(dtext[i], NULL);

			if (memcmp(&want, &m->dbls[i], sizeof want) != 0) {
				fprintf(stderr, "number %s: got %.17g, want %.17g\n", dtext[i], m->dbls[i], want);
				test_assert(0);
			}
		}
		for (i = 0; i < ni; i++)
			test_assert(m->ints[i] == (int32_t) itext[i]);
		collect_clear(&c);
	}
#undef RND
}

/* Digit runs of every length, in the integer part and the fraction, where the
 * lexer takes them 8 bytes at a time: the same as strtod(). */
static void
test_number_digit_runs(void)
{
	int n;

	for (n = 1; n <= 24; n++) {
		char want_text[5][64], text[512], *t = text;
		char digits[32];
		Collect c;
		JsonTest__All *m;
		int i;

		for (i = 0; i < n; i++)
			digits[i] = (char) ((i * 7 % 9) + '1');
		digits[n] = '\0';
		sprintf(want_text[0], "%s", digits);
		sprintf(want_text[1], "-%s.5", digits);
		sprintf(want_text[2], "0.%s", digits);
		sprintf(want_text[3], "0.000%s9e2", digits);
		sprintf(want_text[4], "9%s.%s", digits, digits);
		t += sprintf(t, "{\"dbls\":[");
		for (i = 0; i < 5; i++)
			t += sprintf(t, "%s%s", i ? "," : "", want_text[i]);
		sprintf(t, "]}");
		expect_ok_same_for_all_chunks(ALL_DESC, 0, text, 1, &c);
		m = (JsonTest__All *) c.msgs[0];
		test_assert(m->n_dbls == 5);
		for (i = 0; i < 5; i++) {
			double want = strtod(want_text[i], NULL);

			test_assert(memcmp(&want, &m->dbls[i], sizeof want) == 0);
		}
		collect_clear(&c);
	}
}

/* Numbers in fields that are not repeated (stored without the text read again). */
static void
test_scalar_numbers(void)
{
	uint64_t seed = 987;
	int round;

#define RND(n) (seed = seed * 6364136223846793005ULL + 1442695040888963407ULL, (unsigned) (seed >> 33) % (n))
	for (round = 0; round < 300; round++) {
		char text[256], d[64], *t = d;
		int k, n = 1 + (int) RND(18);
		Collect c;
		JsonTest__All *m;
		double want;
		long long iv = (long long) RND(2000000000u) * (round % 3 ? 1 : 1000) - 1000000000LL;

		if (RND(2))
			*t++ = '-';
		*t++ = (char) ('1' + RND(9));
		for (k = 1; k < n; k++)
			*t++ = (char) ('0' + RND(10));
		if (RND(3)) {
			*t++ = '.';
			for (k = (int) RND(12) + 1; k > 0; k--)
				*t++ = (char) ('0' + RND(10));
		}
		if (RND(4) == 0)
			t += sprintf(t, "e%+d", (int) RND(40) - 20);
		*t = '\0';
		want = strtod(d, NULL);
		sprintf(text, "{\"dbl\":%s,\"flt\":%s,\"i64\":%lld,\"i32\":%d,\"s64\":%lld}", d, d, iv,
			(int) (iv % 1000000), -iv);
		expect_ok_same_for_all_chunks(ALL_DESC, 0, text, 1, &c);
		m = (JsonTest__All *) c.msgs[0];
		test_assert(memcmp(&want, &m->dbl, sizeof want) == 0);
		test_assert(m->flt == (float) want);
		test_assert(m->i64 == iv && m->i32 == (int32_t) (iv % 1000000) && m->s64 == -iv);
		collect_clear(&c);
	}
#undef RND
}

/* ---- whole documents: the same as the parser, for good and bad input ---- */

static int
read_doc(const char *text, size_t len, unsigned flags, Collect *c, ProtobufCJsonError *err)
{
	ProtobufCJsonParserOptions o = PROTOBUF_C_JSON_PARSER_OPTIONS_INIT;
	ProtobufCJsonParser *r;
	const char *p = text;
	int ok = 1;

	o.descriptor = ALL_DESC;
	o.flags = flags;
	r = protobuf_c_json_parser_new(&o);
	test_assert(r != NULL);
	for (;;) {
		const char *end = NULL;
		const ProtobufCMessage *m = protobuf_c_json_parser_feed_document(r, p, len - (size_t) (p - text), &end);

		if (m == NULL) {
			ok = protobuf_c_json_parser_error(r)->code == PROTOBUF_C_JSON_ERROR_NONE;
			break;
		}
		test_assert(c->n < 64);
		test_assert(collect_cb(m, c));
		test_assert(end > p && end <= text + len);
		p = end;
	}
	*err = *protobuf_c_json_parser_error(r);
	if (err->code != PROTOBUF_C_JSON_ERROR_NONE) {	/* relative to the call's data: make it absolute */
		const char *q;
		uint64_t line = 1, start = 0;

		err->offset += (uint64_t) (p - text);
		for (q = text; q < text + err->offset; q++)
			if (*q == '\n') {
				line++;
				start = (uint64_t) (q - text) + 1;
			}
		err->line = line;
		err->column = err->offset - start + 1;
	}
	protobuf_c_json_parser_free(r);
	return ok;
}

/* ---- the ASCII hint: a string of only ASCII is not checked for UTF-8, any other is ---- */

static void
test_ascii_hint(void)
{
	static const struct { const char *text; int good; } cases[] = {
		{ "{\"str\":\"plain ascii text, long enough for several words of eight bytes\"}", 1 },
		{ "{\"str\":\"caf\xc3\xa9 and more ascii after it, past eight bytes\"}", 1 },
		{ "{\"str\":\"ascii first, a long run of it, then \xc3\xa9\"}", 1 },
		{ "{\"str\":\"\xe2\x82\xac\xf0\x9f\x98\x80 \\u00e9 \\ud83d\\ude00\"}", 1 },
		{ "{\"str\":\"ascii first, a long run of it, then \xff\"}", 0 },
		{ "{\"str\":\"\\u00e9 \\ud83d\\ude00 \\n \\u20ac\"}", 1 },		/* escapes only */
		{ "{\"str\":\"abcdefghijkl \\ud800\"}", 0 },			/* a lone surrogate */
		{ "{\"str\":\"abcdefghijkl \\udc00\"}", 0 },
		{ "{\"str\":\"abcdefghijkl \\ud83d x\"}", 0 },
		{ "{\"str\":\"\xc3\\u00e9\"}", 0 },			/* a sequence cut short by an escape */
		{ "{\"str\":\"\\u00c3\xa9\"}", 0 },			/* and the other way */
		{ "{\"str\":\"\xc3\"}", 0 },			/* a sequence that does not end */
		{ "{\"str\":\"abcdefg\xc0\xaf\"}", 0 },		/* overlong */
		{ "{\"str\":\"abcdefgh\xed\xa0\x80\"}", 0 },	/* a surrogate */
		{ "{\"str\":\"x\xff\\n\"}", 0 },			/* invalid, and with an escape */
		{ "{\"strs\":[\"ascii\",\"\xc3\xa9\",\"a\xff\"]}", 0 },
		{ "{\"strs\":[\"ascii\",\"\xc3\xa9\",\"b\"]}", 1 },
		{ "{\"byId\":{\"7\":{\"name\":\"abcdefghijklmnop\xff\"}}}", 0 },
		{ "{\"counts\":{\"abcdefghijklmnop\xff\":1}}", 0 },	/* a map key */
	};
	static const size_t chunks[] = { 0, 1, 2, 3, 5, 8, 9, 16, 33 };
	size_t t, k;

	for (t = 0; t < sizeof cases / sizeof cases[0]; t++) {
		Collect b;
		ProtobufCJsonError eb;
		int okb;

		for (k = 0; k < sizeof chunks / sizeof chunks[0]; k++) {
			Collect c;
			ProtobufCJsonError ec;
			int ok;

			memset(&c, 0, sizeof c);
			ok = read_text(ALL_DESC, 0, cases[t].text, strlen(cases[t].text), chunks[k], &c, &ec);
			if (ok != cases[t].good)
				fprintf(stderr, "ascii hint: case %zu, chunks of %zu: %d, wanted %d (%s)\n",
					t, chunks[k], ok, cases[t].good, ec.message);
			test_assert(ok == cases[t].good);
			if (!ok)
				test_assert(ec.code == PROTOBUF_C_JSON_ERROR_UTF8);
			collect_clear(&c);
		}
		/* and as a document */
		memset(&b, 0, sizeof b);
		okb = read_doc(cases[t].text, strlen(cases[t].text), 0, &b, &eb);
		test_assert(okb == cases[t].good);
		if (!okb)
			test_assert(eb.code == PROTOBUF_C_JSON_ERROR_UTF8);
		collect_clear(&b);
	}
}

static void
test_feed_document(void)
{
	static const char *const texts[] = {
		"{}",
		"  {\"i32\": 5}  ",
		"{\"i32\":1}{\"i32\":2}\n\n {\"i32\":3}",
		"{\"snake_case_name\":\"a\\n\\u00e9\\ud83d\\ude00\\\"b\",\"str\":\"plain\"}",
		"{\"ints\": [1, 2, \"3\"], \"strs\": [\"a\", \"b\"], \"dbls\": [1, \"NaN\", 2.5e0, -0.0, 12345.678e-3],"
		" \"inners\": [{\"name\": \"n1\", \"value\": 1}, {\"value\": 2}], \"colors\": [\"RED\", 2, \"GREEN\"],"
		" \"blobs\": [\"AA==\", \"AQI\", \"_-8\", \"\"], \"counts\": {\"a\": 1, \"b\": 2},"
		" \"byId\": {\"7\": {\"name\": \"seven\"}, \"-1\": {}}, \"nested\": {\"name\": \"in\"}}",
		"{\"i32\":null,\"str\":null,\"inner\":null}",
		"{\"i32\":true}",
		/* bad */
		"{\"i32\": }",
		"{\"i32\": 1,}",
		"{\"i32\" 1}",
		"{\n  \"i32\": 1,\n  \"str\": \"a\\qb\"}",
		"{\"str\":\"\\u12g4\"}",
		"{\"str\":\"a\tb\"}",
		"{\"i32\":tru}",
		"{\"i32\":truex}",
		"{\"i32\":nul",
		"{\"i32\":01}",
		"{\"i32\":1e}",
		"{\"i32\":-}",
		"{\"i32\":1.}",
		"{\"i32\":1",
		"{\"i32\":1}x",
		"{\"i32\":1} [",
		"{\"nope\":1}",
		"{\"i32\":99999999999}",
		"{\"i32\":\"x\"}",
		"{\"ints\":[1,]}",
		"{\"ints\":[1 2]}",
		"{\"ints\":[1,2}",
		"[1]",
		"{\"str\":\"abc",
		"{\"str\":\"ab\\",
		"{\"inner\":{\"inner\":{\"inner\":{",
		"{\"i32\":1,\"i32\":2}",
		"{1:2}",
	};
	size_t t;

	for (t = 0; t < sizeof texts / sizeof texts[0]; t++) {
		Collect a, b;
		ProtobufCJsonError ea, eb;
		int oka, okb, i;

		memset(&a, 0, sizeof a);
		memset(&b, 0, sizeof b);
		oka = read_text(ALL_DESC, 0, texts[t], strlen(texts[t]), 0, &a, &ea);
		okb = read_doc(texts[t], strlen(texts[t]), 0, &b, &eb);
		if (oka != okb || ea.code != eb.code || ea.offset != eb.offset || ea.line != eb.line ||
		    ea.column != eb.column || a.n != b.n)
			fprintf(stderr, "text %zu %s: stream %d code %d at %llu (%llu:%llu) %s, doc %d code %d at %llu (%llu:%llu) %s\n",
				t, texts[t], oka, (int) ea.code, (unsigned long long) ea.offset,
				(unsigned long long) ea.line, (unsigned long long) ea.column, ea.message,
				okb, (int) eb.code, (unsigned long long) eb.offset,
				(unsigned long long) eb.line, (unsigned long long) eb.column, eb.message);
		test_assert(oka == okb && ea.code == eb.code);
		test_assert(ea.offset == eb.offset && ea.line == eb.line && ea.column == eb.column);
		test_assert(a.n == b.n);
		for (i = 0; i < a.n; i++) {
			size_t la = protobuf_c_message_get_packed_size(a.msgs[i]);
			size_t lb = protobuf_c_message_get_packed_size(b.msgs[i]);
			uint8_t *pa = malloc(la + 1), *pb = malloc(lb + 1);

			protobuf_c_message_pack(a.msgs[i], pa);
			protobuf_c_message_pack(b.msgs[i], pb);
			test_assert(la == lb && memcmp(pa, pb, la) == 0);
			free(pa);
			free(pb);
		}
		collect_clear(&a);
		collect_clear(&b);
	}
	/* one document, with nothing after it, and the others */
	{
		ProtobufCJsonParserOptions o = PROTOBUF_C_JSON_PARSER_OPTIONS_INIT;
		ProtobufCJsonParser *r;
		const char *end;
		const ProtobufCMessage *m;
		static const char two[] = "{\"i32\":1} {\"i32\":2}", blank[] = "  ";

		o.descriptor = ALL_DESC;
		r = protobuf_c_json_parser_new(&o);
		test_assert(r != NULL);
		test_assert(protobuf_c_json_parser_feed_document(r, two, 9, NULL) != NULL);
		test_assert(protobuf_c_json_parser_feed_document(r, two, sizeof two - 1, NULL) == NULL);
		test_assert(protobuf_c_json_parser_error(r)->code == PROTOBUF_C_JSON_ERROR_TRAILING);
		test_assert(protobuf_c_json_parser_feed_document(r, two, 9, &end) == NULL);	/* sticky */
		protobuf_c_json_parser_free(r);

		r = protobuf_c_json_parser_new(&o);
		m = protobuf_c_json_parser_feed_document(r, blank, 2, &end);
		test_assert(m == NULL && end == blank + 2);
		test_assert(protobuf_c_json_parser_error(r)->code == PROTOBUF_C_JSON_ERROR_NONE);
		test_assert(protobuf_c_json_parser_feed_document(r, "  ", 2, NULL) == NULL);
		test_assert(protobuf_c_json_parser_error(r)->code == PROTOBUF_C_JSON_ERROR_INCOMPLETE);
		protobuf_c_json_parser_free(r);
	}
}

/* ---- comments (SKIP_COMMENTS) ---- */

static void
same_messages(const Collect *a, const Collect *b)
{
	int i;

	test_assert(a->n == b->n);
	for (i = 0; i < a->n && i < b->n; i++) {
		size_t la = protobuf_c_message_get_packed_size(a->msgs[i]);
		size_t lb = protobuf_c_message_get_packed_size(b->msgs[i]);
		uint8_t *pa = malloc(la + 1), *pb = malloc(lb + 1);

		protobuf_c_message_pack(a->msgs[i], pa);
		protobuf_c_message_pack(b->msgs[i], pb);
		test_assert(la == lb && memcmp(pa, pb, la) == 0);
		free(pa);
		free(pb);
	}
}

static void
test_comments(void)
{
	static const struct { const char *with, *without; } good[] = {
		{ "// lead\n{\"i32\": 1} // trail", "{\"i32\": 1}" },
		{ "/* a */ {/* b */\"i32\"/* c */:/* d */1/* e */,/* f */\"str\"/**/:\"x\"/***/}/* g */",
		  "{\"i32\":1,\"str\":\"x\"}" },
		{ "{\"ints\":[/*x*/1/*y*/,/*z*/2//q\n,3/**/]}", "{\"ints\":[1,2,3]}" },
		{ "{\"i32\":1//c\n}", "{\"i32\":1}" },
		{ "{\"i32\":1}/*a*//*b*/{\"i32\":2}//c\n// d\n{\"i32\":3}", "{\"i32\":1}{\"i32\":2}{\"i32\":3}" },
		{ "{ // c\n \"i32\" // c\n : // c\n 5 // c\n }", "{\"i32\":5}" },
		{ "{\"str\":\"a//b/*c*/ \\/\"}", "{\"str\":\"a//b/*c*/ \\/\"}" },
		{ "{/**/}", "{}" },
		{ "{\"ints\":[/**/]}", "{\"ints\":[]}" },
		{ "{\"i32\":null//c\n}", "{\"i32\":null}" },
		{ "{\"ints\":[1/**/,2]}", "{\"ints\":[1,2]}" },
		{ "{\"dbls\":[1.5e2/**/,0.25//x\n]}", "{\"dbls\":[1.5e2,0.25]}" },
		{ "/***/{}/* * / ** */", "{}" },
		{ "{\"i32\":1}/* multi\nline\n*/{\"i32\":2}", "{\"i32\":1}{\"i32\":2}" },
		{ "{\"i32\":1}//", "{\"i32\":1}" },
		{ "//only a comment", "" },
	};
	static const char *const bad[] = {
		"{\"i32\":1} /",
		"{\"i32\":1} /x",
		"{\"i32\":1} /* open",
		"{\"i32\": /* open }",
		"{\"i32\":1} /*/ x",
		"{/}",
		"{\"i32\"/:1}",
		"{\"i32\":1}/* a */x",
		"{\"i32\":1,/*c*/}",
		"{\"i32\":1 /*c*/ \"str\":\"x\"}",
		"{\"i32\":/**/}",
		"/",
		"{\"i32\":1/}",
		"{\n/* a\nb */\n\"i32\": x}",
		"{\"i32\":1 // c\n",
		"{\"ints\":[1 /* c */ 2]}",
		"{\"i32\":tr/**/ue}",
		"{\"i32\":1 /* a **/ /",
	};
	static const size_t chunks[] = { 1, 2, 3, 7 };
	size_t t, k;

	for (t = 0; t < sizeof good / sizeof good[0] + sizeof bad / sizeof bad[0]; t++) {
		int is_good = t < sizeof good / sizeof good[0];
		const char *text = is_good ? good[t].with : bad[t - sizeof good / sizeof good[0]];
		Collect a, b, c;
		ProtobufCJsonError ea, eb, ec;
		int oka, okb, okc;

		memset(&a, 0, sizeof a);
		memset(&b, 0, sizeof b);
		oka = read_text(ALL_DESC, PROTOBUF_C_JSON_PARSER_SKIP_COMMENTS, text, strlen(text), 0, &a, &ea);
		okb = read_doc(text, strlen(text), PROTOBUF_C_JSON_PARSER_SKIP_COMMENTS, &b, &eb);
		if (oka != okb || ea.code != eb.code || ea.offset != eb.offset || ea.line != eb.line ||
		    ea.column != eb.column)
			fprintf(stderr, "comments %zu %s: stream %d code %d at %llu (%llu:%llu) %s, doc %d code %d at %llu (%llu:%llu) %s\n",
				t, text, oka, (int) ea.code, (unsigned long long) ea.offset,
				(unsigned long long) ea.line, (unsigned long long) ea.column, ea.message,
				okb, (int) eb.code, (unsigned long long) eb.offset,
				(unsigned long long) eb.line, (unsigned long long) eb.column, eb.message);
		test_assert(oka == okb && ea.code == eb.code);
		test_assert(ea.offset == eb.offset && ea.line == eb.line && ea.column == eb.column);
		same_messages(&a, &b);
		test_assert(oka == is_good);
		for (k = 0; k < sizeof chunks / sizeof chunks[0]; k++) {
			memset(&c, 0, sizeof c);
			okc = read_text(ALL_DESC, PROTOBUF_C_JSON_PARSER_SKIP_COMMENTS, text, strlen(text),
					chunks[k], &c, &ec);
			test_assert(okc == oka && ec.code == ea.code && ec.offset == ea.offset);
			test_assert(ec.line == ea.line && ec.column == ea.column);
			same_messages(&a, &c);
			collect_clear(&c);
		}
		if (is_good) {		/* the same as the text without the comments */
			memset(&c, 0, sizeof c);
			test_assert(read_text(ALL_DESC, 0, good[t].without, strlen(good[t].without), 0, &c, NULL));
			same_messages(&a, &c);
			collect_clear(&c);
		}
		collect_clear(&a);
		collect_clear(&b);
	}
	/* without the flag a comment is a syntax error, as before */
	test_assert(error_of("{\"i32\":1} // c\n", 0) == PROTOBUF_C_JSON_ERROR_SYNTAX);
	test_assert(error_of("{/**/}", 0) == PROTOBUF_C_JSON_ERROR_SYNTAX);
	{
		Collect b;
		ProtobufCJsonError eb;

		memset(&b, 0, sizeof b);
		test_assert(!read_doc("{\"i32\":1} // c\n", 14, 0, &b, &eb));
		test_assert(eb.code == PROTOBUF_C_JSON_ERROR_SYNTAX || eb.code == PROTOBUF_C_JSON_ERROR_TRAILING);
		collect_clear(&b);
	}
	/* a comment is not a value: SINGLE_VALUE still wants one, and a long comment is no "long value" */
	{
		Collect c;
		ProtobufCJsonParserOptions o = PROTOBUF_C_JSON_PARSER_OPTIONS_INIT;
		ProtobufCJsonParser *r;
		char big[300];

		memset(&c, 0, sizeof c);
		test_assert(!read_text(ALL_DESC, PROTOBUF_C_JSON_PARSER_SKIP_COMMENTS | PROTOBUF_C_JSON_PARSER_SINGLE_VALUE,
				       "// nothing\n", 11, 0, &c, NULL));
		test_assert(!read_text(ALL_DESC, PROTOBUF_C_JSON_PARSER_SKIP_COMMENTS | PROTOBUF_C_JSON_PARSER_SINGLE_VALUE,
				       "{} // c\n{}", 10, 0, &c, NULL));
		collect_clear(&c);
		memset(big, 'x', sizeof big);
		big[0] = big[1] = '/';
		o.descriptor = ALL_DESC;
		o.on_message = collect_cb;
		o.user_data = &c;
		o.flags = PROTOBUF_C_JSON_PARSER_SKIP_COMMENTS;
		o.max_value_size = 10;
		r = protobuf_c_json_parser_new(&o);
		test_assert(r != NULL);
		test_assert(protobuf_c_json_parser_feed(r, "{}", 2));
		test_assert(protobuf_c_json_parser_feed(r, big, sizeof big));
		test_assert(protobuf_c_json_parser_finish(r));
		protobuf_c_json_parser_free(r);
		collect_clear(&c);
	}
}

static void
test_parser_reset(void)
{
	ProtobufCJsonParserOptions o = PROTOBUF_C_JSON_PARSER_OPTIONS_INIT;
	ProtobufCJsonParser *r;
	Collect c;
	static const char bad[] = "{\"i32\":\n1,\n\"nope\":2}", good[] = "{\"i32\":7}";
	const char *end;
	const ProtobufCMessage *m;

	memset(&c, 0, sizeof c);
	o.descriptor = ALL_DESC;
	o.on_message = collect_cb;
	o.user_data = &c;
	r = protobuf_c_json_parser_new(&o);
	test_assert(r != NULL);

	/* after an error */
	test_assert(!protobuf_c_json_parser_feed(r, bad, sizeof bad - 1));
	test_assert(protobuf_c_json_parser_error(r)->line == 3);
	test_assert(!protobuf_c_json_parser_feed(r, good, sizeof good - 1));	/* sticky */
	protobuf_c_json_parser_reset(r);
	test_assert(protobuf_c_json_parser_error(r)->code == PROTOBUF_C_JSON_ERROR_NONE);
	test_assert(protobuf_c_json_parser_feed(r, good, sizeof good - 1));
	test_assert(protobuf_c_json_parser_finish(r));
	test_assert(c.n == 1 && ((JsonTest__All *) c.msgs[0])->i32 == 7);

	/* in the middle of a value, and the position starts again */
	test_assert(protobuf_c_json_parser_feed(r, "{\"str\":\"ab", 10));
	protobuf_c_json_parser_reset(r);
	test_assert(protobuf_c_json_parser_finish(r));
	test_assert(!protobuf_c_json_parser_feed(r, bad, sizeof bad - 1));
	test_assert(protobuf_c_json_parser_error(r)->line == 3);
	test_assert(protobuf_c_json_parser_error(r)->offset == 11);

	/* documents */
	protobuf_c_json_parser_reset(r);
	m = protobuf_c_json_parser_feed_document(r, bad, sizeof bad - 1, &end);
	test_assert(m == NULL && protobuf_c_json_parser_error(r)->code == PROTOBUF_C_JSON_ERROR_UNKNOWN_FIELD);
	protobuf_c_json_parser_reset(r);
	m = protobuf_c_json_parser_feed_document(r, good, sizeof good - 1, &end);
	test_assert(m != NULL && end == good + sizeof good - 1);
	protobuf_c_json_parser_free(r);
	collect_clear(&c);
}

static void
test_repeated_maps_oneof(void)
{
	static const char text[] =
		"{\"ints\": [1, 2, \"3\"], \"strs\": [\"a\", \"b\"],"
		" \"inners\": [{\"name\": \"n1\", \"value\": 1}, {\"value\": 2}],"
		" \"colors\": [\"RED\", 2, \"GREEN\"],"
		" \"blobs\": [\"AA==\", \"AQI\", \"_-8\", \"\"],"
		" \"dbls\": [1, \"NaN\", 2.5e0],"
		" \"counts\": {\"a\": 1, \"b\": 2},"
		" \"byId\": {\"7\": {\"name\": \"seven\"}, \"-1\": {}},"
		" \"flags\": {\"true\": \"yes\", \"false\": \"no\"},"
		" \"nested\": {\"name\": \"in\"}}";
	Collect c;
	JsonTest__All *m;
	size_t i;

	expect_ok_same_for_all_chunks(ALL_DESC, 0, text, 1, &c);
	m = (JsonTest__All *) c.msgs[0];
	test_assert(m->n_ints == 3 && m->ints[0] == 1 && m->ints[2] == 3);
	test_assert(m->n_strs == 2 && strcmp(m->strs[1], "b") == 0);
	test_assert(m->n_inners == 2 && strcmp(m->inners[0]->name, "n1") == 0 &&
	       m->inners[1]->value == 2 && m->inners[1]->name[0] == '\0');
	test_assert(m->n_colors == 3 && m->colors[1] == JSON_TEST__COLOR__GREEN);
	test_assert(m->n_blobs == 4 && m->blobs[0].len == 1 && m->blobs[0].data[0] == 0 &&
	       m->blobs[1].len == 2 && m->blobs[2].len == 2 &&
	       m->blobs[2].data[0] == 0xff && m->blobs[2].data[1] == 0xef &&
	       m->blobs[3].len == 0);
	test_assert(m->n_dbls == 3 && m->dbls[0] == 1 && isnan(m->dbls[1]) &&
	       m->dbls[2] == 2.5);
	test_assert(m->n_counts == 2);
	for (i = 0; i < m->n_counts; i++) {
		if (strcmp(m->counts[i]->key, "a") == 0)
			test_assert(m->counts[i]->value == 1);
		else
			test_assert(strcmp(m->counts[i]->key, "b") == 0 &&
			       m->counts[i]->value == 2);
	}
	test_assert(m->n_by_id == 2);
	for (i = 0; i < m->n_by_id; i++) {
		if (m->by_id[i]->key == 7)
			test_assert(strcmp(m->by_id[i]->value->name, "seven") == 0);
		else
			test_assert(m->by_id[i]->key == -1 && m->by_id[i]->value != NULL);
	}
	test_assert(m->n_flags == 2);
	for (i = 0; i < m->n_flags; i++)
		test_assert(strcmp(m->flags[i]->value, m->flags[i]->key ? "yes" : "no") == 0);
	test_assert(m->choice_case == JSON_TEST__ALL__CHOICE_NESTED);
	test_assert(strcmp(m->nested->name, "in") == 0);
	collect_clear(&c);

	/* empty containers */
	test_assert(READ_CH(ALL_DESC, 0, 0, &c, NULL, "{\"ints\":[],\"counts\":{},\"strs\":[ ]}"));
	m = (JsonTest__All *) c.msgs[0];
	test_assert(m->n_ints == 0 && m->n_counts == 0 && m->n_strs == 0);
	collect_clear(&c);

	/* a long array grows through several arena blocks */
	{
		char *big = malloc(40000);
		size_t n = 0;
		int k;

		n += (size_t) sprintf(big + n, "{\"ints\":[");
		for (k = 0; k < 5000; k++)
			n += (size_t) sprintf(big + n, "%s%d", k ? "," : "", k);
		n += (size_t) sprintf(big + n, "]}");
		test_assert(read_text(ALL_DESC, 0, big, n, 0, &c, NULL));
		m = (JsonTest__All *) c.msgs[0];
		test_assert(m->n_ints == 5000 && m->ints[4999] == 4999);
		collect_clear(&c);
		test_assert(read_text(ALL_DESC, 0, big, n, 100, &c, NULL));
		test_assert(((JsonTest__All *) c.msgs[0])->n_ints == 5000);
		collect_clear(&c);
		free(big);
	}
}

static void
test_stream_of_values(void)
{
	static const char text[] =
		"{\"i32\":1}{\"i32\":2}\n\n  {\"i32\":3}\r\n"
		"{\"str\":\"}{\\\"[\"}\t{\"inner\":{\"name\":\"{\"}}\n";
	Collect c;

	expect_ok_same_for_all_chunks(ALL_DESC, 0, text, 5, &c);
	test_assert(((JsonTest__All *) c.msgs[0])->i32 == 1);
	test_assert(((JsonTest__All *) c.msgs[1])->i32 == 2);
	test_assert(((JsonTest__All *) c.msgs[2])->i32 == 3);
	test_assert(strcmp(((JsonTest__All *) c.msgs[3])->str, "}{\"[") == 0);
	test_assert(strcmp(((JsonTest__All *) c.msgs[4])->inner->name, "{") == 0);
	collect_clear(&c);

	/* no input at all is fine, unless one value is required */
	test_assert(READ_CH(ALL_DESC, 0, 0, &c, NULL, "") && c.n == 0);
	test_assert(READ_CH(ALL_DESC, 0, 0, &c, NULL, " \n ") && c.n == 0);
	test_assert(error_of("", PROTOBUF_C_JSON_PARSER_SINGLE_VALUE) ==
	       PROTOBUF_C_JSON_ERROR_INCOMPLETE);
	test_assert(READ_CH(ALL_DESC, PROTOBUF_C_JSON_PARSER_SINGLE_VALUE, 0, &c, NULL, " {} \n") && c.n == 1);
	collect_clear(&c);
	test_assert(error_of("{} {}", PROTOBUF_C_JSON_PARSER_SINGLE_VALUE) ==
	       PROTOBUF_C_JSON_ERROR_TRAILING);
}

static void
test_errors(void)
{
	Collect c;
	ProtobufCJsonError err;
	const char *text = "{\n  \"i32\": 1,\n  \"bogus\": 2\n}";

	memset(&c, 0, sizeof c);
	test_assert(!read_text(ALL_DESC, 0, text, strlen(text), 0, &c, &err));
	test_assert(err.code == PROTOBUF_C_JSON_ERROR_UNKNOWN_FIELD);
	test_assert(err.line == 3 && err.column == 3);
	test_assert(err.offset == (uint64_t) (strstr(text, "\"bogus\"") - text));
	test_assert(strstr(err.message, "bogus") != NULL);
	test_assert(c.n == 0);		/* nothing is delivered from a bad value */

	test_assert(error_of("{\"i32\":1,\"i32\":2}", 0) == PROTOBUF_C_JSON_ERROR_DUPLICATE);
	test_assert(error_of("{\"snake_case_name\":\"a\",\"snakeCaseName\":\"b\"}", 0) ==
	       PROTOBUF_C_JSON_ERROR_DUPLICATE);
	test_assert(error_of("{\"i32\":\"x\"}", 0) == PROTOBUF_C_JSON_ERROR_TYPE);
	test_assert(error_of("{\"i32\":1.5}", 0) == PROTOBUF_C_JSON_ERROR_RANGE);
	test_assert(error_of("{\"i32\":2147483648}", 0) == PROTOBUF_C_JSON_ERROR_RANGE);
	test_assert(error_of("{\"i32\":-2147483649}", 0) == PROTOBUF_C_JSON_ERROR_RANGE);
	test_assert(error_of("{\"u32\":-1}", 0) == PROTOBUF_C_JSON_ERROR_RANGE);
	test_assert(error_of("{\"u64\":18446744073709551616}", 0) == PROTOBUF_C_JSON_ERROR_RANGE);
	test_assert(error_of("{\"flt\":1e39}", 0) == PROTOBUF_C_JSON_ERROR_RANGE);
	test_assert(error_of("{\"dbl\":1e999}", 0) == PROTOBUF_C_JSON_ERROR_RANGE);
	test_assert(error_of("{\"i32\":true}", 0) == PROTOBUF_C_JSON_ERROR_TYPE);
	test_assert(error_of("{\"flag\":1}", 0) == PROTOBUF_C_JSON_ERROR_TYPE);
	test_assert(error_of("{\"str\":5}", 0) == PROTOBUF_C_JSON_ERROR_TYPE);
	test_assert(error_of("{\"inner\":[]}", 0) == PROTOBUF_C_JSON_ERROR_TYPE);
	test_assert(error_of("{\"ints\":5}", 0) == PROTOBUF_C_JSON_ERROR_TYPE);
	test_assert(error_of("{\"ints\":[null]}", 0) == PROTOBUF_C_JSON_ERROR_TYPE);
	test_assert(error_of("{\"counts\":{\"a\":\"x\"}}", 0) == PROTOBUF_C_JSON_ERROR_TYPE);
	test_assert(error_of("{\"byId\":{\"abc\":{}}}", 0) == PROTOBUF_C_JSON_ERROR_TYPE);
	test_assert(error_of("{\"flags\":{\"maybe\":\"x\"}}", 0) == PROTOBUF_C_JSON_ERROR_TYPE);
	test_assert(error_of("{\"color\":\"BLUE\"}", 0) == PROTOBUF_C_JSON_ERROR_UNKNOWN_ENUM);
	test_assert(error_of("{\"data\":\"@@\"}", 0) == PROTOBUF_C_JSON_ERROR_BASE64);
	test_assert(error_of("{\"data\":\"A\"}", 0) == PROTOBUF_C_JSON_ERROR_BASE64);
	test_assert(error_of("{\"data\":\"AB==\"}", 0) == PROTOBUF_C_JSON_ERROR_BASE64);
	test_assert(error_of("{\"str\":\"\\ud800\"}", 0) == PROTOBUF_C_JSON_ERROR_UTF8);
	test_assert(error_of("{\"str\":\"\\udc00\"}", 0) == PROTOBUF_C_JSON_ERROR_UTF8);
	test_assert(error_of("{\"str\":\"a\\u0000b\"}", 0) == PROTOBUF_C_JSON_ERROR_UTF8);
	test_assert(error_of("{\"str\":\"\xff\"}", 0) == PROTOBUF_C_JSON_ERROR_UTF8);
	test_assert(error_of("{\"str\":\"\xc0\x80\"}", 0) == PROTOBUF_C_JSON_ERROR_UTF8);
	test_assert(error_of("{\"text\":\"a\",\"big\":1}", 0) == PROTOBUF_C_JSON_ERROR_ONEOF);
	test_assert(error_of("{\"i32\":1,}", 0) == PROTOBUF_C_JSON_ERROR_SYNTAX);
	test_assert(error_of("{\"i32\" 1}", 0) == PROTOBUF_C_JSON_ERROR_SYNTAX);
	test_assert(error_of("{\"i32\":01}", 0) == PROTOBUF_C_JSON_ERROR_SYNTAX);
	test_assert(error_of("{\"i32\":+1}", 0) == PROTOBUF_C_JSON_ERROR_TYPE);
	test_assert(error_of("{i32:1}", 0) == PROTOBUF_C_JSON_ERROR_SYNTAX);
	test_assert(error_of("{\"str\":\"a\tb\"}", 0) == PROTOBUF_C_JSON_ERROR_SYNTAX);
	test_assert(error_of("{\"str\":\"\\x\"}", 0) == PROTOBUF_C_JSON_ERROR_SYNTAX);
	test_assert(error_of("[{}]", 0) == PROTOBUF_C_JSON_ERROR_SYNTAX);
	test_assert(error_of("{} x", 0) == PROTOBUF_C_JSON_ERROR_SYNTAX);
	test_assert(error_of("{\"ints\":[1}", 0) == PROTOBUF_C_JSON_ERROR_SYNTAX);
	test_assert(error_of("{\"i32\":1}}", 0) == PROTOBUF_C_JSON_ERROR_SYNTAX);
	/* well-known types are not read, yet */
	{
		ProtobufCMessageDescriptor fake = json_test__inner__descriptor;

		fake.name = "google.protobuf.Timestamp";
		test_assert(!READ_CH(&fake, 0, 0, &c, &err, "{}"));
		test_assert(err.code == PROTOBUF_C_JSON_ERROR_UNSUPPORTED);
	}

	/* the input ends inside a value */
	test_assert(!READ_CH(ALL_DESC, 0, 0, &c, &err, "{\"inner\":{\"name\":\"a\"}"));
	test_assert(err.code == PROTOBUF_C_JSON_ERROR_INCOMPLETE);
	test_assert(!READ_CH(ALL_DESC, 0, 3, &c, &err, "{\"str\":\"ab"));
	test_assert(err.code == PROTOBUF_C_JSON_ERROR_INCOMPLETE);
	collect_clear(&c);
}

static void
test_limits_and_abort(void)
{
	ProtobufCJsonParserOptions o = PROTOBUF_C_JSON_PARSER_OPTIONS_INIT;
	ProtobufCJsonParser *r;
	Collect c;
	const char *deep = "{\"zzz\":[[[[[[1]]]]]]}";
	const char *two = "{\"i32\":1}{\"i32\":2}{\"i32\":3}";

	memset(&c, 0, sizeof c);
	o.descriptor = ALL_DESC;
	o.on_message = collect_cb;
	o.user_data = &c;
	o.flags = PROTOBUF_C_JSON_PARSER_IGNORE_UNKNOWN_FIELDS;
	o.max_depth = 4;
	r = protobuf_c_json_parser_new(&o);
	test_assert(!protobuf_c_json_parser_feed(r, deep, strlen(deep)));
	test_assert(protobuf_c_json_parser_error(r)->code == PROTOBUF_C_JSON_ERROR_TOO_DEEP);
	/* a failed parser stays failed */
	test_assert(!protobuf_c_json_parser_feed(r, "{}", 2));
	test_assert(!protobuf_c_json_parser_finish(r));
	protobuf_c_json_parser_free(r);

	o.max_depth = 0;
	o.max_value_size = 20;
	r = protobuf_c_json_parser_new(&o);
	test_assert(protobuf_c_json_parser_feed(r, "{\"i32\":1}", 9));	/* 9 bytes */
	test_assert(!protobuf_c_json_parser_feed(r, "{\"str\":\"0123456789abcdef\"}", 26));
	test_assert(protobuf_c_json_parser_error(r)->code == PROTOBUF_C_JSON_ERROR_TOO_LARGE);
	protobuf_c_json_parser_free(r);
	/* the same split into pieces */
	r = protobuf_c_json_parser_new(&o);
	test_assert(protobuf_c_json_parser_feed(r, "{\"str\":\"0123", 12));
	test_assert(!protobuf_c_json_parser_feed(r, "456789abcdef\"}", 14));
	test_assert(protobuf_c_json_parser_error(r)->code == PROTOBUF_C_JSON_ERROR_TOO_LARGE);
	protobuf_c_json_parser_free(r);
	collect_clear(&c);

	/* the callback says stop */
	c.stop_after = 2;
	o.max_value_size = 0;
	o.flags = 0;
	r = protobuf_c_json_parser_new(&o);
	test_assert(!protobuf_c_json_parser_feed(r, two, strlen(two)));
	test_assert(protobuf_c_json_parser_error(r)->code == PROTOBUF_C_JSON_ERROR_ABORTED);
	test_assert(c.n == 2);
	protobuf_c_json_parser_free(r);
	collect_clear(&c);

	/* bad options, and freeing nothing */
	o.descriptor = NULL;
	test_assert(protobuf_c_json_parser_new(&o) == NULL);
	o.descriptor = ALL_DESC;
	test_assert(protobuf_c_json_parser_new(NULL) == NULL);
	protobuf_c_json_parser_free(NULL);

	/* unknown things can be ignored: unknown fields (which must still be
	 * JSON), and enum values */
	{
		Collect k;
		ProtobufCJsonError err;
		JsonTest__All *m;

		memset(&k, 0, sizeof k);
		test_assert(READ_CH(ALL_DESC, PROTOBUF_C_JSON_PARSER_IGNORE_UNKNOWN_FIELDS, 0, &k, NULL, "{\"zzz\":{\"a\":[1,2,{\"b\":null,\"c\":\"}\"}]},\"i32\":3}"));
		test_assert(((JsonTest__All *) k.msgs[0])->i32 == 3);
		collect_clear(&k);
		test_assert(!READ_CH(ALL_DESC, PROTOBUF_C_JSON_PARSER_IGNORE_UNKNOWN_FIELDS, 0, &k, &err, "{\"zzz\":[1,,2]}"));
		test_assert(err.code == PROTOBUF_C_JSON_ERROR_SYNTAX);
		test_assert(READ_CH(ALL_DESC, PROTOBUF_C_JSON_PARSER_IGNORE_UNKNOWN_ENUM_VALUES, 0, &k, NULL, "{\"color\":\"BLUE\",\"colors\":[\"RED\",\"BLUE\"]}"));
		m = (JsonTest__All *) k.msgs[0];
		test_assert(m->color == 0 && m->n_colors == 1);
		collect_clear(&k);
	}
}

static void
test_proto2(void)
{
	Collect c;
	ProtobufCJsonError err;
	JsonTest2__Req *m;
	const ProtobufCMessageDescriptor *d = &json_test2__req__descriptor;

	memset(&c, 0, sizeof c);
	expect_ok_same_for_all_chunks(d, 0,
		"{\"a\":1,\"mode\":\"ON\",\"text\":\"t\",\"modes\":[\"ON\",0]}", 1, &c);
	m = (JsonTest2__Req *) c.msgs[0];
	test_assert(m->a == 1 && m->has_mode && m->mode == JSON_TEST2__MODE__ON);
	test_assert(m->text != NULL && strcmp(m->text, "t") == 0);
	test_assert(m->n_modes == 2 && m->modes[1] == JSON_TEST2__MODE__OFF);
	collect_clear(&c);

	/* presence is not invented */
	test_assert(READ_CH(d, 0, 0, &c, NULL, "{\"a\":2}"));
	m = (JsonTest2__Req *) c.msgs[0];
	test_assert(!m->has_mode && m->text == NULL);
	collect_clear(&c);

	test_assert(!READ_CH(d, 0, 0, &c, &err, "{\"mode\":\"ON\"}"));
	test_assert(err.code == PROTOBUF_C_JSON_ERROR_REQUIRED);
	test_assert(strstr(err.message, "a") != NULL);
	test_assert(!READ_CH(d, 0, 0, &c, &err, "{\"a\":null}"));
	test_assert(err.code == PROTOBUF_C_JSON_ERROR_REQUIRED);

	/* a closed enum does not take numbers it does not have */
	test_assert(!READ_CH(d, 0, 0, &c, &err, "{\"a\":1,\"mode\":5}"));
	test_assert(err.code == PROTOBUF_C_JSON_ERROR_UNKNOWN_ENUM);
	test_assert(READ_CH(d, PROTOBUF_C_JSON_PARSER_IGNORE_UNKNOWN_ENUM_VALUES, 0, &c, NULL, "{\"a\":1,\"mode\":5}"));
	test_assert(!((JsonTest2__Req *) c.msgs[0])->has_mode);
	collect_clear(&c);
	/* the open enum of the proto3 file does */
	test_assert(READ_CH(ALL_DESC, 0, 0, &c, NULL, "{\"color\":77}"));
	test_assert(((JsonTest__All *) c.msgs[0])->color == 77);
	collect_clear(&c);
}

/* ---- secure mode: an allocator that checks what it is given back ---- */

typedef struct {
	long live;
	long freed_nonzero;		/* blocks given back that held data */
	long freed_blocks;
} Checker;

typedef struct {
	size_t size;
	size_t pad;
} BlockHeader;

static void *
chk_alloc(void *data, size_t size)
{
	Checker *k = data;
	BlockHeader *h = malloc(sizeof *h + size);

	if (h == NULL)
		return NULL;
	h->size = size;
	memset(h + 1, 0xA5, size);	/* garbage: the parser must not rely on zero */
	k->live++;
	return h + 1;
}

static void
chk_free(void *data, void *p)
{
	Checker *k = data;
	BlockHeader *h = (BlockHeader *) p - 1;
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
	const JsonTest__Secret *msg;		/* where it was */
	const char *password;
	const uint8_t *key;
	int seen;
} Spy;

static protobuf_c_boolean
spy_cb(const ProtobufCMessage *m, void *user_data)
{
	Spy *s = user_data;
	const JsonTest__Secret *sec = (const JsonTest__Secret *) m;

	test_assert(strcmp(sec->user, "alice") == 0);
	test_assert(strcmp(sec->password, "hunter2hunter2") == 0);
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
		"{\"user\":\"alice\",\"password\":\"hunter2hunter2\","
		"\"key\":\"c2VjcmV0a2V5MTIzNA==\"}";
	ProtobufCAllocator a = { chk_alloc, chk_free, k };
	ProtobufCJsonParserOptions o = PROTOBUF_C_JSON_PARSER_OPTIONS_INIT;
	ProtobufCJsonParser *r;
	Spy spy = { 0 };
	size_t i, len = sizeof text - 1;
	int wiped;
	unsigned char zero[64] = { 0 };

	o.descriptor = &json_test__secret__descriptor;
	o.on_message = spy_cb;
	o.user_data = &spy;
	o.flags = flags;
	o.allocator = &a;
	r = protobuf_c_json_parser_new(&o);
	test_assert(r != NULL);
	for (i = 0; i < len; i += chunk)
		test_assert(protobuf_c_json_parser_feed(r, text + i,
						   len - i < chunk ? len - i : chunk));
	test_assert(protobuf_c_json_parser_finish(r));
	test_assert(spy.seen == 1);
	/* The parser still owns that memory (it is kept for the next message):
	 * has it been cleared? */
	wiped = memcmp(spy.password, zero, 14) == 0 && memcmp(spy.key, zero, 13) == 0 &&
		memcmp(spy.msg, zero, sizeof *spy.msg) == 0;
	protobuf_c_json_parser_free(r);
	test_assert(k->live == 0);
	return wiped;
}

static void
test_secure(void)
{
	Checker k;

	/* without the flag the memory keeps what it held... */
	memset(&k, 0, sizeof k);
	test_assert(!run_secure(0, 1000, &k));
	test_assert(k.freed_nonzero > 0);
	memset(&k, 0, sizeof k);
	test_assert(!run_secure(0, 1, &k));
	test_assert(k.freed_nonzero > 0);

	/* ...and with it, nothing is given back that is not zero, and what the
	 * callback saw is zero by the time the feed call returns, whether the
	 * text was parsed in place or collected */
	memset(&k, 0, sizeof k);
	test_assert(run_secure(PROTOBUF_C_JSON_PARSER_SECURE, 1000, &k));
	test_assert(k.freed_blocks > 0 && k.freed_nonzero == 0);
	memset(&k, 0, sizeof k);
	test_assert(run_secure(PROTOBUF_C_JSON_PARSER_SECURE, 1, &k));
	test_assert(k.freed_blocks > 0 && k.freed_nonzero == 0);
	memset(&k, 0, sizeof k);
	test_assert(run_secure(PROTOBUF_C_JSON_PARSER_SECURE, 5, &k));
	test_assert(k.freed_nonzero == 0);

	/* a failed read, and blocks beyond the first, are wiped too */
	{
		ProtobufCAllocator a = { chk_alloc, chk_free, &k };
		ProtobufCJsonParserOptions o = PROTOBUF_C_JSON_PARSER_OPTIONS_INIT;
		ProtobufCJsonParser *r;
		char *big = malloc(60000);
		size_t n = 0;
		int i;
		Collect c;

		memset(&k, 0, sizeof k);
		memset(&c, 0, sizeof c);
		o.descriptor = ALL_DESC;
		o.on_message = collect_cb;
		o.user_data = &c;
		o.flags = PROTOBUF_C_JSON_PARSER_SECURE;
		o.allocator = &a;
		r = protobuf_c_json_parser_new(&o);
		n += (size_t) sprintf(big + n, "{\"strs\":[");
		for (i = 0; i < 3000; i++)
			n += (size_t) sprintf(big + n, "%s\"password-%d\"", i ? "," : "", i);
		n += (size_t) sprintf(big + n, "],\"i32\":\"oops\"}");
		test_assert(!protobuf_c_json_parser_feed(r, big, n / 2) ||
		       !protobuf_c_json_parser_feed(r, big + n / 2, n - n / 2));
		protobuf_c_json_parser_free(r);
		test_assert(k.live == 0 && k.freed_nonzero == 0);
		free(big);
		collect_clear(&c);
	}
}

/* ---- writing ---- */

static char *
write_json(const ProtobufCMessage *m, unsigned flags)
{
	uint8_t pad[64];
	ProtobufCBufferSimple out = PROTOBUF_C_BUFFER_SIMPLE_INIT(pad);
	ProtobufCJsonPrintOptions o = PROTOBUF_C_JSON_PRINT_OPTIONS_INIT;
	char *rv = NULL;

	ProtobufCJsonFracturedOptions fo = PROTOBUF_C_JSON_FRACTURED_OPTIONS_INIT;

	o.flags = flags & ~(TEST_PRETTY | TEST_FRACTURED | TEST_NARROW);
	o.format = (flags & TEST_FRACTURED) ? PROTOBUF_C_JSON_PRINT_FORMAT_FRACTURED :
		   (flags & TEST_PRETTY) ? PROTOBUF_C_JSON_PRINT_FORMAT_PRETTY : PROTOBUF_C_JSON_PRINT_FORMAT_COMPACT;
	if (flags & TEST_NARROW) {
		fo.max_total_line_length = 40;
		fo.flags |= PROTOBUF_C_JSON_FRACTURED_ALLOW_TABLE_SEGMENTS;
		o.fractured = &fo;
	}
	if (protobuf_c_json_print(m, (ProtobufCBuffer *) &out, &o)) {
		rv = malloc(out.len + 1);
		memcpy(rv, out.data, out.len);
		rv[out.len] = '\0';
	}
	PROTOBUF_C_BUFFER_SIMPLE_CLEAR(&out);
	return rv;
}

#define EXPECT_JSON(msg, flags, want) \
	do { \
		char *got_ = write_json((const ProtobufCMessage *) (msg), flags); \
		if (got_ == NULL || strcmp(got_, want) != 0) { \
			fprintf(stderr, "json write mismatch at line %d:\n got: %s\nwant: %s\n", \
				__LINE__, got_ ? got_ : "(failed)", want); \
			test_assert(0); \
		} \
		free(got_); \
	} while (0)

static void
test_print_basics(void)
{
	JsonTest__All all = JSON_TEST__ALL__INIT;
	JsonTest__Inner inner = JSON_TEST__INNER__INIT;
	JsonTest__Secret sec = JSON_TEST__SECRET__INIT;

	EXPECT_JSON(&all, 0, "{}");
	EXPECT_JSON(&all, TEST_PRETTY, "{}");

	all.i32 = -5;
	all.i64 = INT64_MIN;
	all.u64 = UINT64_MAX;
	all.u32 = 4000000000u;
	all.flag = 1;
	all.str = "a\"b\\c\n\t\x01\xc3\xa9";
	all.color = JSON_TEST__COLOR__GREEN;
	EXPECT_JSON(&all, 0,
		"{\"i32\":-5,\"i64\":\"-9223372036854775808\",\"u32\":4000000000,"
		"\"u64\":\"18446744073709551615\",\"flag\":true,"
		"\"str\":\"a\\\"b\\\\c\\n\\t\\u0001\xc3\xa9\",\"color\":\"GREEN\"}");
	EXPECT_JSON(&all, PROTOBUF_C_JSON_PRINT_ENUMS_AS_NUMBERS,
		"{\"i32\":-5,\"i64\":\"-9223372036854775808\",\"u32\":4000000000,"
		"\"u64\":\"18446744073709551615\",\"flag\":true,"
		"\"str\":\"a\\\"b\\\\c\\n\\t\\u0001\xc3\xa9\",\"color\":2}");
	all.color = (JsonTest__Color) 77;		/* no name: the number */
	all.str = NULL;
	all.u32 = all.u64 = 0;
	all.i64 = 0;
	EXPECT_JSON(&all, PROTOBUF_C_JSON_PRINT_NEWLINE,
		"{\"i32\":-5,\"flag\":true,\"color\":77}\n");

	/* numbers: the shortest text that reads back */
	memset(&all, 0, sizeof all);
	all.base.descriptor = ALL_DESC;
	all.dbl = 0.1;
	all.flt = 0.1f;
	EXPECT_JSON(&all, 0, "{\"flt\":0.1,\"dbl\":0.1}");
	all.dbl = 1e20;
	all.flt = 16777216.0f;
	EXPECT_JSON(&all, 0, "{\"flt\":16777216,\"dbl\":1e+20}");
	all.dbl = -2.5;
	all.flt = 1.0f / 3.0f;
	EXPECT_JSON(&all, 0, "{\"flt\":0.33333334,\"dbl\":-2.5}");
	all.dbl = 1.0 / 3.0;
	all.flt = INFINITY;
	EXPECT_JSON(&all, 0, "{\"flt\":\"Infinity\",\"dbl\":0.3333333333333333}");
	all.dbl = NAN;
	all.flt = -INFINITY;
	EXPECT_JSON(&all, 0, "{\"flt\":\"-Infinity\",\"dbl\":\"NaN\"}");

	/* bytes, and a message field */
	memset(&all, 0, sizeof all);
	all.base.descriptor = ALL_DESC;
	all.data.len = 4;
	all.data.data = (uint8_t *) "\xff\xef\0\1";
	inner.name = "in";
	all.inner = &inner;
	EXPECT_JSON(&all, 0, "{\"data\":\"/+8AAQ==\",\"inner\":{\"name\":\"in\"}}");
	EXPECT_JSON(&all, TEST_PRETTY,
		"{\n  \"data\": \"/+8AAQ==\",\n  \"inner\": {\n    \"name\": \"in\"\n  }\n}");

	/* names */
	memset(&all, 0, sizeof all);
	all.base.descriptor = ALL_DESC;
	all.snake_case_name = "s";
	all.renamed = "r";
	EXPECT_JSON(&all, 0, "{\"snakeCaseName\":\"s\",\"customName\":\"r\"}");
	EXPECT_JSON(&all, PROTOBUF_C_JSON_PRINT_PROTO_NAMES,
		"{\"snake_case_name\":\"s\",\"renamed\":\"r\"}");

	/* a descriptor from older generated code does not give the JSON name of a field that is
	 * the name in lowerCamelCase, which is derived; and a JSON name that has to be escaped
	 * (a quote, or other than ASCII) is written escaped, not as it is */
	{
		ProtobufCMessageDescriptor old = *ALL_DESC;
		ProtobufCFieldDescriptor *fl = malloc(old.n_fields * sizeof *fl);
		unsigned i;

		memcpy(fl, old.fields, old.n_fields * sizeof *fl);
		for (i = 0; i < old.n_fields; i++) {
			if (strcmp(fl[i].name, "snake_case_name") == 0)
				fl[i].json_name = NULL;
			else if (strcmp(fl[i].name, "renamed") == 0)
				fl[i].json_name = "we\"ird\xc3\xa9";
		}
		old.fields = fl;
		old.aux = NULL;
		all.base.descriptor = &old;
		EXPECT_JSON(&all, 0, "{\"snakeCaseName\":\"s\",\"we\\\"ird\xc3\xa9\":\"r\"}");
		EXPECT_JSON(&all, PROTOBUF_C_JSON_PRINT_ASCII,
			"{\"snakeCaseName\":\"s\",\"we\\\"ird\\u00e9\":\"r\"}");
		EXPECT_JSON(&all, PROTOBUF_C_JSON_PRINT_PROTO_NAMES,
			"{\"snake_case_name\":\"s\",\"renamed\":\"r\"}");
		all.base.descriptor = ALL_DESC;
		free(fl);
	}

	/* ASCII: 2, 3 and 4 byte characters at the ends of their ranges, in a string,
	 * a map key and a JSON name */
	{
		JsonTest__All a = JSON_TEST__ALL__INIT;
		JsonTest__All__CountsEntry entry = JSON_TEST__ALL__COUNTS_ENTRY__INIT;
		JsonTest__All__CountsEntry *entries[1] = { &entry };

		a.str = "a\xc2\x80\xdf\xbf\xe0\xa0\x80\xef\xbf\xbf\xf0\x90\x80\x80\xf4\x8f\xbf\xbf\x7f\nz";
		entry.key = "\xc3\xa9";
		entry.value = 1;
		a.counts = entries;
		a.n_counts = 1;
		EXPECT_JSON(&a, PROTOBUF_C_JSON_PRINT_ASCII,
			"{\"str\":\"a\\u0080\\u07ff\\u0800\\uffff\\ud800\\udc00\\udbff\\udfff\x7f\\nz\","
			"\"counts\":{\"\\u00e9\":1}}");
	}

	/* defaults */
	memset(&sec, 0, sizeof sec);
	sec.base.descriptor = &json_test__secret__descriptor;
	EXPECT_JSON(&sec, 0, "{}");
	EXPECT_JSON(&sec, PROTOBUF_C_JSON_PRINT_EMIT_DEFAULTS,
		"{\"user\":\"\",\"password\":\"\",\"key\":\"\"}");
	{
		JsonTest__All e = JSON_TEST__ALL__INIT;

		EXPECT_JSON(&e, PROTOBUF_C_JSON_PRINT_EMIT_DEFAULTS | PROTOBUF_C_JSON_PRINT_PROTO_NAMES,
			"{\"i32\":0,\"i64\":\"0\",\"u32\":0,\"u64\":\"0\",\"s32\":0,"
			"\"s64\":\"0\",\"f32\":0,\"f64\":\"0\",\"sf32\":0,\"sf64\":\"0\","
			"\"flt\":0,\"dbl\":0,\"flag\":false,\"str\":\"\",\"data\":\"\","
			"\"color\":\"COLOR_UNSPECIFIED\",\"ints\":[],\"strs\":[],"
			"\"inners\":[],\"colors\":[],\"blobs\":[],"
			"\"counts\":{},\"by_id\":{},\"flags\":{},"
			"\"snake_case_name\":\"\",\"renamed\":\"\",\"dbls\":[]}");
	}
}

static void
test_print_containers(void)
{
	JsonTest__All all = JSON_TEST__ALL__INIT;
	JsonTest__Inner i1 = JSON_TEST__INNER__INIT, i2 = JSON_TEST__INNER__INIT;
	JsonTest__Inner *inners[2] = { &i1, &i2 };
	int32_t ints[3] = { 1, -2, 3 };
	char *strs[2] = { "a", "b" };
	JsonTest__Color colors[2] = { JSON_TEST__COLOR__RED, (JsonTest__Color) 9 };
	JsonTest__All__CountsEntry c1 = JSON_TEST__ALL__COUNTS_ENTRY__INIT;
	JsonTest__All__CountsEntry *counts[1] = { &c1 };
	JsonTest__All__ByIdEntry b1 = JSON_TEST__ALL__BY_ID_ENTRY__INIT;
	JsonTest__All__ByIdEntry *by_id[1] = { &b1 };
	JsonTest__All__FlagsEntry f1 = JSON_TEST__ALL__FLAGS_ENTRY__INIT,
		f2 = JSON_TEST__ALL__FLAGS_ENTRY__INIT;
	JsonTest__All__FlagsEntry *flags[2] = { &f1, &f2 };
	JsonTest__Inner val = JSON_TEST__INNER__INIT;

	i1.name = "x";
	i1.value = 1;
	all.n_ints = 3; all.ints = ints;
	all.n_strs = 2; all.strs = strs;
	all.n_inners = 2; all.inners = inners;
	all.n_colors = 2; all.colors = colors;
	c1.key = "k"; c1.value = 7;
	all.n_counts = 1; all.counts = counts;
	val.name = "v";
	b1.key = -3; b1.value = &val;
	all.n_by_id = 1; all.by_id = by_id;
	f1.key = 1; f1.value = "y";
	f2.key = 0; f2.value = "n";
	all.n_flags = 2; all.flags = flags;
	all.choice_case = JSON_TEST__ALL__CHOICE_BIG;
	all.big = 1234567890123LL;

	EXPECT_JSON(&all, 0,
		"{\"ints\":[1,-2,3],\"strs\":[\"a\",\"b\"],"
		"\"inners\":[{\"name\":\"x\",\"value\":1},{}],"
		"\"colors\":[\"RED\",9],"
		"\"counts\":{\"k\":7},\"byId\":{\"-3\":{\"name\":\"v\"}},"
		"\"flags\":{\"true\":\"y\",\"false\":\"n\"},\"big\":\"1234567890123\"}");
	EXPECT_JSON(&all, TEST_PRETTY,
		"{\n  \"ints\": [\n    1,\n    -2,\n    3\n  ],\n"
		"  \"strs\": [\n    \"a\",\n    \"b\"\n  ],\n"
		"  \"inners\": [\n    {\n      \"name\": \"x\",\n      \"value\": 1\n    },\n"
		"    {}\n  ],\n"
		"  \"colors\": [\n    \"RED\",\n    9\n  ],\n"
		"  \"counts\": {\n    \"k\": 7\n  },\n"
		"  \"byId\": {\n    \"-3\": {\n      \"name\": \"v\"\n    }\n  },\n"
		"  \"flags\": {\n    \"true\": \"y\",\n    \"false\": \"n\"\n  },\n"
		"  \"big\": \"1234567890123\"\n}");

	/* a oneof member that is not the selected one is not written */
	all.choice_case = JSON_TEST__ALL__CHOICE_TEXT;
	all.text = "t";
	{
		char *s = write_json(&all.base, 0);

		test_assert(strstr(s, "\"text\":\"t\"") != NULL && strstr(s, "big") == NULL);
		free(s);
	}
}

static void
test_print_proto2_and_errors(void)
{
	JsonTest2__Req r = JSON_TEST2__REQ__INIT;
	JsonTest__All all = JSON_TEST__ALL__INIT;
	uint8_t pad[64];
	ProtobufCBufferSimple out = PROTOBUF_C_BUFFER_SIMPLE_INIT(pad);

	r.a = 0;
	EXPECT_JSON(&r, 0, "{\"a\":0}");		/* required: always */
	r.has_mode = 1;
	r.mode = JSON_TEST2__MODE__OFF;
	EXPECT_JSON(&r, 0, "{\"a\":0,\"mode\":\"OFF\"}");
	r.text = "t";
	EXPECT_JSON(&r, 0, "{\"a\":0,\"mode\":\"OFF\",\"text\":\"t\"}");

	/* what cannot be written */
	all.str = "bad \xff utf8";
	test_assert(!protobuf_c_json_print(&all.base, (ProtobufCBuffer *) &out, NULL));
	PROTOBUF_C_BUFFER_SIMPLE_CLEAR(&out);
	{
		ProtobufCMessageDescriptor fake = json_test__inner__descriptor;
		JsonTest__Inner in = JSON_TEST__INNER__INIT;

		fake.name = "google.protobuf.Timestamp";
		in.base.descriptor = &fake;
		test_assert(write_json(&in.base, 0) == NULL);
	}
}

/* Whatever we write, we can read back, whichever way it is written. */
/* ---- the fractured format ---- */

static char *
write_fractured(const ProtobufCMessage *m, unsigned flags, const ProtobufCJsonFracturedOptions *fo)
{
	uint8_t pad[64];
	ProtobufCBufferSimple out = PROTOBUF_C_BUFFER_SIMPLE_INIT(pad);
	ProtobufCJsonPrintOptions o = PROTOBUF_C_JSON_PRINT_OPTIONS_INIT;
	char *rv = NULL;

	o.flags = flags;
	o.format = PROTOBUF_C_JSON_PRINT_FORMAT_FRACTURED;
	o.fractured = fo;
	if (protobuf_c_json_print(m, (ProtobufCBuffer *) &out, &o)) {
		rv = malloc(out.len + 1);
		memcpy(rv, out.data, out.len);
		rv[out.len] = '\0';
	}
	PROTOBUF_C_BUFFER_SIMPLE_CLEAR(&out);
	return rv;
}

/* The message of a JSON text (the Collect that holds it is leaked: it is a test). */
static ProtobufCMessage *
message_of(const char *text)
{
	Collect *c = calloc(1, sizeof *c);

	test_assert(read_text(ALL_DESC, 0, text, strlen(text), 0, c, NULL) && c->n == 1);
	return c->msgs[0];
}

static int
same_packed(const ProtobufCMessage *a, const ProtobufCMessage *b)
{
	size_t la = protobuf_c_message_get_packed_size(a), lb = protobuf_c_message_get_packed_size(b);
	uint8_t *pa = malloc(la + 1), *pb = malloc(lb + 1);
	int same;

	protobuf_c_message_pack(a, pa);
	protobuf_c_message_pack(b, pb);
	same = la == lb && memcmp(pa, pb, la) == 0;
	free(pa);
	free(pb);
	return same;
}

#define EXPECT_FRACTURED(msg, flags, fo, want) \
	do { \
		char *got_ = write_fractured(msg, flags, fo); \
		if (got_ == NULL || strcmp(got_, want) != 0) { \
			fprintf(stderr, "fractured write mismatch at line %d:\n%s\nwant:\n%s\n", \
				__LINE__, got_ ? got_ : "(failed)", want); \
			test_assert(0); \
		} \
		free(got_); \
	} while (0)

static void
test_print_fractured(void)
{
	/* The expected texts were made by this printer and checked by eye against what FracturedJson
	 * does for the same settings: they keep it from changing by accident. */
	static const char doc_text[] =
		"{\"i32\":5,\"str\":\"hello\",\"ints\":[1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25],"
		"\"dbls\":[1.5,22.25,3,-4.125,100,0.001,7.5],"
		"\"inners\":[{\"name\":\"turret\",\"value\":400},{\"name\":\"assassin\",\"value\":80},"
		"{\"name\":\"b\",\"value\":-4},{\"name\":\"pittrap\"}],"
		"\"counts\":{\"a\":1,\"bb\":22},\"byId\":{\"7\":{\"name\":\"seven\",\"value\":7},\"-1\":{}},"
		"\"nested\":{\"name\":\"in\"}}";
	const ProtobufCMessage *doc = message_of(doc_text);
	const ProtobufCMessage *small = message_of("{\"i32\":5,\"inners\":[{\"name\":\"a\",\"value\":1}],\"ints\":[1,2]}");
	const ProtobufCMessage *empty = message_of("{}");
	const ProtobufCMessage *nums = message_of(
		"{\"dbls\":[1.5,22.25,3,-4.125,100,0.001,7,8,9,10,11,12,13,14,15,16,17,18,19,20]}");
	const ProtobufCJsonFracturedOptions fo_default = PROTOBUF_C_JSON_FRACTURED_OPTIONS_INIT;
	ProtobufCJsonFracturedOptions fo;
	unsigned seed = 12345, iter;

	/* small defaults */
	fo = fo_default;
	EXPECT_FRACTURED(small, 0, &fo,
		"{\n"
		"    \"i32\"   : 5,\n"
		"    \"ints\"  : [1, 2],\n"
		"    \"inners\": [ {\"name\": \"a\", \"value\": 1} ]\n"
		"}");

	/* empty */
	fo = fo_default;
	EXPECT_FRACTURED(empty, 0, &fo,
		"{}");

	/* empty expanded */
	fo = fo_default;
	fo.always_expand_depth = 0;
	EXPECT_FRACTURED(empty, 0, &fo,
		"{\n"
		"}");

	/* 60 columns */
	fo = fo_default;
	fo.max_total_line_length = 60;
	EXPECT_FRACTURED(doc, 0, &fo,
		"{\n"
		"    \"i32\"   : 5,\n"
		"    \"str\"   : \"hello\",\n"
		"    \"ints\"  : [\n"
		"         1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13,\n"
		"        14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25\n"
		"    ],\n"
		"    \"inners\": [\n"
		"        {\"name\": \"turret\",   \"value\": 400},\n"
		"        {\"name\": \"assassin\", \"value\":  80},\n"
		"        {\"name\": \"b\",        \"value\":  -4},\n"
		"        {\"name\": \"pittrap\"               }\n"
		"    ],\n"
		"    \"counts\": {\"a\": 1, \"bb\": 22},\n"
		"    \"byId\"  : {\n"
		"        \"7\" : {\"name\": \"seven\", \"value\": 7},\n"
		"        \"-1\": {                           }\n"
		"    },\n"
		"    \"nested\": {\"name\": \"in\"},\n"
		"    \"dbls\"  : [1.5, 22.25, 3, -4.125, 100, 0.001, 7.5]\n"
		"}");

	/* 40 columns */
	fo = fo_default;
	fo.max_total_line_length = 40;
	EXPECT_FRACTURED(doc, 0, &fo,
		"{\n"
		"    \"i32\"   : 5,\n"
		"    \"str\"   : \"hello\",\n"
		"    \"ints\"  : [\n"
		"         1,  2,  3,  4,  5,  6,  7,  8,\n"
		"         9, 10, 11, 12, 13, 14, 15, 16,\n"
		"        17, 18, 19, 20, 21, 22, 23, 24,\n"
		"        25\n"
		"    ],\n"
		"    \"inners\": [\n"
		"        {\n"
		"            \"name\" : \"turret\",\n"
		"            \"value\": 400\n"
		"        },\n"
		"        {\n"
		"            \"name\" : \"assassin\",\n"
		"            \"value\": 80\n"
		"        },\n"
		"        {\"name\": \"b\", \"value\": -4},\n"
		"        {\"name\": \"pittrap\"}\n"
		"    ],\n"
		"    \"counts\": {\"a\": 1, \"bb\": 22},\n"
		"    \"byId\"  : {\n"
		"        \"7\" : {\n"
		"            \"name\" : \"seven\",\n"
		"            \"value\": 7\n"
		"        },\n"
		"        \"-1\": {}\n"
		"    },\n"
		"    \"nested\": {\"name\": \"in\"},\n"
		"    \"dbls\"  : [\n"
		"          1.5  ,  22.25 ,   3    ,\n"
		"         -4.125, 100    ,   0.001,\n"
		"          7.5\n"
		"    ]\n"
		"}");

	/* no inline and no compact */
	fo = fo_default;
	fo.max_inline_complexity = 0;
	fo.max_compact_array_complexity = 0;
	fo.max_table_row_complexity = -1;
	EXPECT_FRACTURED(nums, 0, &fo,
		"{\n"
		"    \"dbls\": [\n"
		"        1.5,\n"
		"        22.25,\n"
		"        3,\n"
		"        -4.125,\n"
		"        100,\n"
		"        0.001,\n"
		"        7,\n"
		"        8,\n"
		"        9,\n"
		"        10,\n"
		"        11,\n"
		"        12,\n"
		"        13,\n"
		"        14,\n"
		"        15,\n"
		"        16,\n"
		"        17,\n"
		"        18,\n"
		"        19,\n"
		"        20\n"
		"    ]\n"
		"}");

	/* normalize */
	fo = fo_default;
	fo.max_total_line_length = 50;
	fo.number_alignment = PROTOBUF_C_JSON_NUMBER_ALIGN_NORMALIZE;
	EXPECT_FRACTURED(nums, 0, &fo,
		"{\n"
		"    \"dbls\": [\n"
		"          1.500,  22.250,   3.000,  -4.125,\n"
		"        100.000,   0.001,   7.000,   8.000,\n"
		"          9.000,  10.000,  11.000,  12.000,\n"
		"         13.000,  14.000,  15.000,  16.000,\n"
		"         17.000,  18.000,  19.000,  20.000\n"
		"    ]\n"
		"}");

	/* right and commas after */
	fo = fo_default;
	fo.max_total_line_length = 60;
	fo.number_alignment = PROTOBUF_C_JSON_NUMBER_ALIGN_RIGHT;
	fo.table_comma_placement = PROTOBUF_C_JSON_COMMA_AFTER_PADDING;
	EXPECT_FRACTURED(doc, 0, &fo,
		"{\n"
		"    \"i32\"   : 5,\n"
		"    \"str\"   : \"hello\",\n"
		"    \"ints\"  : [\n"
		"         1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13,\n"
		"        14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25\n"
		"    ],\n"
		"    \"inners\": [\n"
		"        {\"name\": \"turret\"  , \"value\": 400},\n"
		"        {\"name\": \"assassin\", \"value\":  80},\n"
		"        {\"name\": \"b\"       , \"value\":  -4},\n"
		"        {\"name\": \"pittrap\"               }\n"
		"    ],\n"
		"    \"counts\": {\"a\": 1, \"bb\": 22},\n"
		"    \"byId\"  : {\n"
		"        \"7\" : {\"name\": \"seven\", \"value\": 7},\n"
		"        \"-1\": {                           }\n"
		"    },\n"
		"    \"nested\": {\"name\": \"in\"},\n"
		"    \"dbls\"  : [1.5, 22.25, 3, -4.125, 100, 0.001, 7.5]\n"
		"}");

	/* collapsed brackets */
	fo = fo_default;
	fo.max_total_line_length = 50;
	fo.flags |= PROTOBUF_C_JSON_FRACTURED_COLLAPSE_OPENING_BRACKETS;
	fo.flags |= PROTOBUF_C_JSON_FRACTURED_COLLAPSE_CLOSING_BRACKETS;
	EXPECT_FRACTURED(doc, 0, &fo,
		"{   \"i32\"   : 5,\n"
		"    \"str\"   : \"hello\",\n"
		"    \"ints\"  : [\n"
		"         1,  2,  3,  4,  5,  6,  7,  8,  9, 10,\n"
		"        11, 12, 13, 14, 15, 16, 17, 18, 19, 20,\n"
		"        21, 22, 23, 24, 25],\n"
		"    \"inners\": [\n"
		"        {\"name\": \"turret\",   \"value\": 400},\n"
		"        {\"name\": \"assassin\", \"value\":  80},\n"
		"        {\"name\": \"b\",        \"value\":  -4},\n"
		"        {\"name\": \"pittrap\"               }   ],\n"
		"    \"counts\": {\"a\": 1, \"bb\": 22},\n"
		"    \"byId\"  : {\n"
		"        \"7\" : {\"name\": \"seven\", \"value\": 7},\n"
		"        \"-1\": {                           }   },\n"
		"    \"nested\": {\"name\": \"in\"},\n"
		"    \"dbls\"  : [\n"
		"          1.5  ,  22.25 ,   3    ,  -4.125,\n"
		"        100    ,   0.001,   7.5  ] }");

	/* padding and colons */
	fo = fo_default;
	fo.max_total_line_length = 50;
	fo.flags |= PROTOBUF_C_JSON_FRACTURED_COLON_BEFORE_PADDING;
	fo.flags &= ~PROTOBUF_C_JSON_FRACTURED_COLON_PADDING;
	fo.flags &= ~PROTOBUF_C_JSON_FRACTURED_COMMA_PADDING;
	fo.flags &= ~PROTOBUF_C_JSON_FRACTURED_NESTED_BRACKET_PADDING;
	fo.flags |= PROTOBUF_C_JSON_FRACTURED_SIMPLE_BRACKET_PADDING;
	EXPECT_FRACTURED(doc, 0, &fo,
		"{\n"
		"    \"i32\":   5,\n"
		"    \"str\":   \"hello\",\n"
		"    \"ints\":  [\n"
		"         1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,\n"
		"        15,16,17,18,19,20,21,22,23,24,25\n"
		"    ],\n"
		"    \"inners\":[\n"
		"        { \"name\":\"turret\",  \"value\":400 },\n"
		"        { \"name\":\"assassin\",\"value\": 80 },\n"
		"        { \"name\":\"b\",       \"value\": -4 },\n"
		"        { \"name\":\"pittrap\"              }\n"
		"    ],\n"
		"    \"counts\":{ \"a\":1,\"bb\":22 },\n"
		"    \"byId\":  {\n"
		"        \"7\": { \"name\":\"seven\",\"value\":7 },\n"
		"        \"-1\":{                          }\n"
		"    },\n"
		"    \"nested\":{ \"name\":\"in\" },\n"
		"    \"dbls\":  [ 1.5,22.25,3,-4.125,100,0.001,7.5 ]\n"
		"}");

	/* tabs, prefix and crlf */
	fo = fo_default;
	fo.max_total_line_length = 20;
	fo.flags |= PROTOBUF_C_JSON_FRACTURED_USE_TAB_TO_INDENT;
	fo.prefix_string = "//";
	fo.eol = PROTOBUF_C_JSON_EOL_CRLF;
	EXPECT_FRACTURED(small, 0, &fo,
		"//{\r\n"
		"//\t\"i32\"   : 5,\r\n"
		"//\t\"ints\"  : [\r\n"
		"//\t\t1,\r\n"
		"//\t\t2\r\n"
		"//\t],\r\n"
		"//\t\"inners\": [\r\n"
		"//\t\t{\r\n"
		"//\t\t\t\"name\": \"a\",\r\n"
		"//\t\t\t\"value\": 1\r\n"
		"//\t\t}\r\n"
		"//\t]\r\n"
		"//}");

	/* always expand */
	fo = fo_default;
	fo.always_expand_depth = 1;
	fo.max_total_line_length = 200;
	EXPECT_FRACTURED(doc, 0, &fo,
		"{\n"
		"    \"i32\"   : 5,\n"
		"    \"str\"   : \"hello\",\n"
		"    \"ints\"  : [\n"
		"         1,\n"
		"         2,\n"
		"         3,\n"
		"         4,\n"
		"         5,\n"
		"         6,\n"
		"         7,\n"
		"         8,\n"
		"         9,\n"
		"        10,\n"
		"        11,\n"
		"        12,\n"
		"        13,\n"
		"        14,\n"
		"        15,\n"
		"        16,\n"
		"        17,\n"
		"        18,\n"
		"        19,\n"
		"        20,\n"
		"        21,\n"
		"        22,\n"
		"        23,\n"
		"        24,\n"
		"        25\n"
		"    ],\n"
		"    \"inners\": [\n"
		"        {\"name\": \"turret\",   \"value\": 400},\n"
		"        {\"name\": \"assassin\", \"value\":  80},\n"
		"        {\"name\": \"b\",        \"value\":  -4},\n"
		"        {\"name\": \"pittrap\"               }\n"
		"    ],\n"
		"    \"counts\": {\n"
		"        \"a\" :  1,\n"
		"        \"bb\": 22\n"
		"    },\n"
		"    \"byId\"  : {\n"
		"        \"7\" : {\"name\": \"seven\", \"value\": 7},\n"
		"        \"-1\": {                           }\n"
		"    },\n"
		"    \"nested\": {\n"
		"        \"name\": \"in\"\n"
		"    },\n"
		"    \"dbls\"  : [\n"
		"          1.5  ,\n"
		"         22.25 ,\n"
		"          3    ,\n"
		"         -4.125,\n"
		"        100    ,\n"
		"          0.001,\n"
		"          7.5\n"
		"    ]\n"
		"}");

	/* table segments */
	fo = fo_default;
	fo.max_total_line_length = 40;
	fo.flags |= PROTOBUF_C_JSON_FRACTURED_ALLOW_TABLE_SEGMENTS;
	fo.max_table_row_complexity = 1;
	EXPECT_FRACTURED(doc, 0, &fo,
		"{\n"
		"    \"i32\"   : 5,\n"
		"    \"str\"   : \"hello\",\n"
		"    \"ints\"  : [\n"
		"         1,  2,  3,  4,  5,  6,  7,  8,\n"
		"         9, 10, 11, 12, 13, 14, 15, 16,\n"
		"        17, 18, 19, 20, 21, 22, 23, 24,\n"
		"        25\n"
		"    ],\n"
		"    \"inners\": [\n"
		"        {\n"
		"            \"name\" : \"turret\",\n"
		"            \"value\": 400\n"
		"        },\n"
		"        {\n"
		"            \"name\" : \"assassin\",\n"
		"            \"value\": 80\n"
		"        },\n"
		"        {\"name\": \"b\", \"value\": -4},\n"
		"        {\"name\": \"pittrap\"}\n"
		"    ],\n"
		"    \"counts\": {\"a\": 1, \"bb\": 22},\n"
		"    \"byId\"  : {\n"
		"        \"7\" : {\n"
		"            \"name\" : \"seven\",\n"
		"            \"value\": 7\n"
		"        },\n"
		"        \"-1\": {}\n"
		"    },\n"
		"    \"nested\": {\"name\": \"in\"},\n"
		"    \"dbls\"  : [\n"
		"          1.5  ,  22.25 ,   3    ,\n"
		"         -4.125, 100    ,   0.001,\n"
		"          7.5\n"
		"    ]\n"
		"}");

	/* the same text for the options that are left out and the ones that are the defaults */
	{
		char *a = write_fractured(doc, 0, NULL), *b = write_fractured(doc, 0, &fo_default);

		test_assert(a != NULL && b != NULL && strcmp(a, b) == 0);
		free(a);
		free(b);
	}
	/* a newline at the end, if asked for, in the style of the line ends */
	fo = fo_default;
	{
		char *a = write_fractured(empty, PROTOBUF_C_JSON_PRINT_NEWLINE, &fo);

		test_assert(a != NULL && strcmp(a, "{}\n") == 0);
		free(a);
		fo.eol = PROTOBUF_C_JSON_EOL_CRLF;
		a = write_fractured(empty, PROTOBUF_C_JSON_PRINT_NEWLINE, &fo);
		test_assert(a != NULL && strcmp(a, "{}\r\n") == 0);
		free(a);
	}
	/* a string that is not UTF-8 cannot be written, as in the other formats */
	{
		ProtobufCMessage *bad = message_of("{\"str\":\"x\"}");

		((JsonTest__All *) bad)->str = (char *) "\xff";
		test_assert(write_fractured(bad, 0, NULL) == NULL);
	}

	/* whatever the options, it is the same JSON: it reads back as the same message */
#define RND(n) ((seed = seed * 1103515245u + 12345u), (int) ((seed >> 16) % (unsigned) (n)))
	for (iter = 0; iter < 400; iter++) {
		const ProtobufCMessage *m = iter % 3 == 0 ? small : doc;
		char *text;
		Collect back;

		fo = fo_default;
		fo.flags = (unsigned) RND(512);
		fo.max_total_line_length = 5 + RND(150);
		fo.max_inline_complexity = RND(4) - 1;
		fo.max_compact_array_complexity = RND(4) - 1;
		fo.max_table_row_complexity = RND(4) - 1;
		fo.max_prop_name_padding = RND(20);
		fo.min_compact_array_row_items = RND(6);
		fo.always_expand_depth = RND(4) - 1;
		fo.indent_spaces = RND(6);
		fo.table_comma_placement = (ProtobufCJsonCommaPlacement) RND(3);
		fo.number_alignment = (ProtobufCJsonNumberAlignment) RND(4);
		fo.eol = (ProtobufCJsonEol) RND(2);
		text = write_fractured(m, RND(2) ? PROTOBUF_C_JSON_PRINT_SECURE : 0, &fo);
		test_assert(text != NULL);
		memset(&back, 0, sizeof back);
		if (!read_text(ALL_DESC, 0, text, strlen(text), 0, &back, NULL))
			fprintf(stderr, "does not read (iteration %u):\n%s\n", iter, text);
		test_assert(back.n == 1);
		/* normalizing numbers may change the text of a number, but the doubles here are exact */
		test_assert(same_packed(m, back.msgs[0]));
		collect_clear(&back);
		free(text);
	}
#undef RND
}

static void
test_print_roundtrip(void)
{
	static const char text[] =
		"{\"i32\":-7,\"i64\":\"9007199254740993\",\"u32\":4294967295,\"u64\":\"1\","
		"\"s32\":-1,\"s64\":\"-1\",\"f32\":5,\"f64\":\"6\",\"sf32\":-5,\"sf64\":\"-6\","
		"\"flt\":0.1,\"dbl\":-1.5e300,\"flag\":true,\"str\":\"h\\u00e9llo \\ud83d\\ude00\\n\","
		"\"data\":\"AQID\",\"color\":\"RED\",\"inner\":{\"name\":\"n\",\"value\":3},"
		"\"ints\":[1,2],\"strs\":[\"a\",\"\"],\"inners\":[{},{\"value\":9}],"
		"\"colors\":[\"GREEN\",5],\"blobs\":[\"\",\"AA==\"],\"dbls\":[0.5,\"NaN\",\"-Infinity\"],"
		"\"counts\":{\"a\":1,\"b\":2},\"byId\":{\"7\":{\"name\":\"s\"},\"-1\":{}},"
		"\"flags\":{\"true\":\"y\",\"false\":\"n\"},\"nested\":{\"name\":\"z\"},"
		"\"snakeCaseName\":\"sc\",\"customName\":\"cn\"}";
	static const unsigned modes[] = {
		0,
		TEST_PRETTY,
		PROTOBUF_C_JSON_PRINT_PROTO_NAMES,
		PROTOBUF_C_JSON_PRINT_ASCII,
		TEST_FRACTURED | PROTOBUF_C_JSON_PRINT_ASCII,
		TEST_PRETTY | PROTOBUF_C_JSON_PRINT_EMIT_DEFAULTS,
		PROTOBUF_C_JSON_PRINT_ENUMS_AS_NUMBERS | PROTOBUF_C_JSON_PRINT_NEWLINE,
		TEST_FRACTURED,
		TEST_FRACTURED | TEST_NARROW | PROTOBUF_C_JSON_PRINT_EMIT_DEFAULTS,
		TEST_FRACTURED | PROTOBUF_C_JSON_PRINT_NEWLINE | PROTOBUF_C_JSON_PRINT_SECURE
	};
	Collect c;
	size_t k;

	memset(&c, 0, sizeof c);
	test_assert(read_text(ALL_DESC, 0, text, sizeof text - 1, 0, &c, NULL));
	for (k = 0; k < sizeof modes / sizeof modes[0]; k++) {
		char *written = write_json(c.msgs[0], modes[k]);
		Collect back;
		uint8_t *a, *b;
		size_t la, lb;
		char *again;

		test_assert(written != NULL);
		memset(&back, 0, sizeof back);
		test_assert(read_text(ALL_DESC, 0, written, strlen(written), 3, &back, NULL));
		test_assert(back.n == 1);
		la = protobuf_c_message_get_packed_size(c.msgs[0]);
		lb = protobuf_c_message_get_packed_size(back.msgs[0]);
		a = malloc(la + 1);
		b = malloc(lb + 1);
		protobuf_c_message_pack(c.msgs[0], a);
		protobuf_c_message_pack(back.msgs[0], b);
		test_assert(la == lb && memcmp(a, b, la) == 0);
		/* and writing the copy gives the same text */
		again = write_json(back.msgs[0], modes[k]);
		test_assert(strcmp(again, written) == 0);
		free(again);
		free(a);
		free(b);
		free(written);
		collect_clear(&back);
	}
	collect_clear(&c);

	/* with NEWLINE it is JSON lines: many writes, one read */
	{
		JsonTest__Inner a = JSON_TEST__INNER__INIT, b = JSON_TEST__INNER__INIT;
		uint8_t pad[64];
		ProtobufCBufferSimple out = PROTOBUF_C_BUFFER_SIMPLE_INIT(pad);
		ProtobufCJsonPrintOptions wo = PROTOBUF_C_JSON_PRINT_OPTIONS_INIT;

		a.name = "one"; a.value = 1;
		b.name = "two"; b.value = 2;
		wo.flags = PROTOBUF_C_JSON_PRINT_NEWLINE;
		test_assert(protobuf_c_json_print(&a.base, (ProtobufCBuffer *) &out, &wo));
		test_assert(protobuf_c_json_print(&b.base, (ProtobufCBuffer *) &out, &wo));
		test_assert(read_text(&json_test__inner__descriptor, 0, (char *) out.data,
				 out.len, 0, &c, NULL));
		test_assert(c.n == 2 && strcmp(((JsonTest__Inner *) c.msgs[1])->name, "two") == 0);
		collect_clear(&c);
		PROTOBUF_C_BUFFER_SIMPLE_CLEAR(&out);
	}
}

/* Colors that can be read, and that strip_colors() can take out again. */
static const ProtobufCJsonColors test_colors = {
	sizeof(ProtobufCJsonColors), "\1n", "\1s", "\1e", "\1d", "\1b", "\1z", "\1p", "\1."
};

static char *
write_colored(const ProtobufCMessage *m, unsigned flags, ProtobufCJsonPrintFormat format,
	      const ProtobufCJsonColors *colors)
{
	uint8_t pad[64];
	ProtobufCBufferSimple out = PROTOBUF_C_BUFFER_SIMPLE_INIT(pad);
	ProtobufCJsonPrintOptions o = PROTOBUF_C_JSON_PRINT_OPTIONS_INIT;
	char *rv;

	o.flags = flags;
	o.format = format;
	o.colors = colors;
	test_assert(protobuf_c_json_print(m, (ProtobufCBuffer *) &out, &o));
	rv = malloc(out.len + 1);
	memcpy(rv, out.data, out.len);
	rv[out.len] = '\0';
	PROTOBUF_C_BUFFER_SIMPLE_CLEAR(&out);
	return rv;
}

/* Remove the test colors in place, checking that each is reset before the next. */
static void
strip_colors(char *s)
{
	char *out = s;
	int open = 0;

	while (*s != '\0') {
		if (*s == '\1') {
			test_assert(open == (s[1] == '.'));
			open = !open;
			s += 2;
		} else {
			*out++ = *s++;
		}
	}
	test_assert(!open);
	*out = '\0';
}

static void
test_print_colors(void)
{
	JsonTest__All a = JSON_TEST__ALL__INIT;
	JsonTest__All__CountsEntry entry = JSON_TEST__ALL__COUNTS_ENTRY__INIT;
	JsonTest__All__CountsEntry *entries[1] = { &entry };
	JsonTest__Color colors[2] = { JSON_TEST__COLOR__GREEN, (JsonTest__Color) 77 };
	ProtobufCJsonColors some = test_colors;
	char *got;
	Collect c;
	int f;

	a.i32 = 5;
	a.i64 = 6;
	a.flag = 1;
	a.str = "x";
	a.colors = colors;
	a.n_colors = 2;
	entry.key = "k";
	entry.value = 1;
	a.counts = entries;
	a.n_counts = 1;
	got = write_colored(&a.base, 0, PROTOBUF_C_JSON_PRINT_FORMAT_COMPACT, &test_colors);
#define P(ch) "\1p" ch "\1."
#define K(name) "\1n\"" name "\"\1." P(":")
	test_assert(strcmp(got,
		P("{") K("i32") "\1d5\1." P(",") K("i64") "\1s\"6\"\1." P(",")
		K("flag") "\1btrue\1." P(",") K("str") "\1s\"x\"\1." P(",")
		K("colors") P("[") "\1e\"GREEN\"\1." P(",") "\1d77\1." P("]") P(",")
		K("counts") P("{") K("k") "\1d1\1." P("}") P("}")) == 0);
	free(got);

	/* a NULL color leaves its kind alone; the others stay */
	some.punctuation = some.name = NULL;
	got = write_colored(&a.base, 0, PROTOBUF_C_JSON_PRINT_FORMAT_COMPACT, &some);
	test_assert(strncmp(got, "{\"i32\":\1d5\1.,\"i64\":", 19) == 0);
	free(got);
#undef P
#undef K

	/* in every format, the output without its colors is the plain output */
	memset(&c, 0, sizeof c);
	{
		static const char text[] =
			"{\"i32\":-7,\"dbl\":\"NaN\",\"flt\":1.5,\"flag\":true,\"str\":\"h\\u00e9\",\"data\":\"AQID\","
			"\"color\":\"RED\",\"inner\":{\"name\":\"n\",\"value\":3},\"ints\":[1,2,3,4,5,6,7,8],"
			"\"inners\":[{\"name\":\"a\",\"value\":1},{\"value\":900},{\"name\":\"ccc\"}],"
			"\"colors\":[\"GREEN\",5,\"RED\"],\"dbls\":[0.5,100.25,3],"
			"\"counts\":{\"a\":1,\"b\":2},\"byId\":{\"7\":{\"name\":\"s\"},\"-1\":{}}}";

		test_assert(read_text(ALL_DESC, 0, text, sizeof text - 1, 0, &c, NULL));
	}
	for (f = PROTOBUF_C_JSON_PRINT_FORMAT_COMPACT; f <= PROTOBUF_C_JSON_PRINT_FORMAT_FRACTURED; f++) {
		static const unsigned flag_sets[] = {
			0, PROTOBUF_C_JSON_PRINT_EMIT_DEFAULTS | PROTOBUF_C_JSON_PRINT_NEWLINE,
			PROTOBUF_C_JSON_PRINT_ASCII | PROTOBUF_C_JSON_PRINT_ENUMS_AS_NUMBERS
		};
		size_t k;

		for (k = 0; k < sizeof flag_sets / sizeof flag_sets[0]; k++) {
			char *plain = write_colored(c.msgs[0], flag_sets[k], (ProtobufCJsonPrintFormat) f, NULL);

			got = write_colored(c.msgs[0], flag_sets[k], (ProtobufCJsonPrintFormat) f, &test_colors);
			test_assert(strchr(got, '\1') != NULL);
			strip_colors(got);
			test_assert(strcmp(got, plain) == 0);
			free(got);
			free(plain);
		}
	}
	collect_clear(&c);
}

static void
test_print_secure(void)
{
	Checker k;
	ProtobufCAllocator a = { chk_alloc, chk_free, &k };
	ProtobufCSecureBuffer sb;
	ProtobufCJsonPrintOptions o = PROTOBUF_C_JSON_PRINT_OPTIONS_INIT;
	JsonTest__All all = JSON_TEST__ALL__INIT;
	char *strs[400];
	char text[400][16];
	char *plain;
	int i;

	for (i = 0; i < 400; i++) {
		snprintf(text[i], sizeof text[i], "secret-%d", i);
		strs[i] = text[i];
	}
	all.n_strs = 400;
	all.strs = strs;
	all.i64 = 123456789012345LL;
	all.dbl = 0.1;
	plain = write_json(&all.base, 0);
	test_assert(plain != NULL);

	/* the flag changes nothing about the output */
	{
		char *sec = write_json(&all.base, PROTOBUF_C_JSON_PRINT_SECURE);

		test_assert(sec != NULL && strcmp(sec, plain) == 0);
		free(sec);
	}

	/* a buffer that grows several times gives back only zeroes */
	memset(&k, 0, sizeof k);
	protobuf_c_secure_buffer_init(&sb, &a);
	o.flags = PROTOBUF_C_JSON_PRINT_SECURE;
	test_assert(protobuf_c_json_print(&all.base, &sb.base, &o));
	test_assert(!sb.failed && sb.len == strlen(plain) && memcmp(sb.data, plain, sb.len) == 0);
	test_assert(k.live == 1 && k.freed_blocks >= 2 && k.freed_nonzero == 0);
	protobuf_c_secure_buffer_clear(&sb);
	test_assert(k.live == 0 && k.freed_nonzero == 0 && sb.data == NULL && sb.len == 0);
	/* and can be used again, with the system allocator too */
	protobuf_c_secure_buffer_init(&sb, NULL);
	test_assert(protobuf_c_json_print(&all.base, &sb.base, &o));
	test_assert(sb.len == strlen(plain));
	protobuf_c_secure_buffer_clear(&sb);
	free(plain);
}

/* the printer gathers 512 bytes at a time, and escapes control characters */
static void
test_print_long_and_control(void)
{
	JsonTest__Inner in = JSON_TEST__INNER__INIT;
	char text[3000], want[3100];
	size_t i, n;
	char *got;

	in.name = "a\rb\bc\fd\te\001f\037g";
	EXPECT_JSON(&in, 0, "{\"name\":\"a\\rb\\bc\\fd\\te\\u0001f\\u001fg\"}");

	/* lengths around the size of the gathering buffer, and far past it,
	 * with a two-byte escape every so often so that one straddles */
	for (n = 500; n < 2900; n += (n < 520 ? 1 : 397)) {
		size_t w = 0;

		for (i = 0; i < n; i++)
			text[i] = i % 101 == 100 ? '\r' : (char) ('a' + i % 26);
		text[n] = 0;
		w += (size_t) sprintf(want + w, "{\"name\":\"");
		for (i = 0; i < n; i++) {
			if (text[i] == '\r')
				w += (size_t) sprintf(want + w, "\\r");
			else
				want[w++] = text[i];
		}
		strcpy(want + w, "\"}");
		in.name = text;
		got = write_json(&in.base, 0);
		test_assert(got != NULL && strcmp(got, want) == 0);
		free(got);
	}
}

static void
test_print_map_keys(void)
{
	static const char json[] =
		"{\"i32\":{\"-2147483648\":1},\"s32\":{\"-1\":2},\"sf32\":{\"2147483647\":3},"
		"\"u32\":{\"4294967295\":4},\"f32\":{\"0\":5},"
		"\"i64\":{\"-9223372036854775808\":6},\"s64\":{\"-5000000000\":7},"
		"\"sf64\":{\"9223372036854775807\":8},"
		"\"u64\":{\"18446744073709551615\":9},\"f64\":{\"5000000000\":10}}";
	Collect c;

	memset(&c, 0, sizeof c);
	test_assert(read_text(&json_test__keys__descriptor, 0, json, sizeof json - 1, 0, &c, NULL));
	EXPECT_JSON(c.msgs[0], 0, json);
	EXPECT_JSON(c.msgs[0], PROTOBUF_C_JSON_PRINT_SECURE, json);
	collect_clear(&c);
}

/* optimize_for = CODE_SIZE leaves out the names that JSON is made of */
static void
test_print_without_names(void)
{
	Foo__TestMessLite lite = FOO__TEST_MESS_LITE__INIT;

	test_assert(lite.base.descriptor->n_fields > 0 &&
	       lite.base.descriptor->fields[0].name == NULL);
	test_assert(write_json(&lite.base, 0) == NULL);
}

int
main(void)
{
	test_scalars();
	test_repeated_maps_oneof();
	test_number_values();
	test_number_digit_runs();
	test_scalar_numbers();
	test_feed_document();
	test_ascii_hint();
	test_parser_reset();
	test_comments();
	test_stream_of_values();
	test_errors();
	test_limits_and_abort();
	test_proto2();
	test_secure();
	test_print_basics();
	test_print_containers();
	test_print_proto2_and_errors();
	test_print_fractured();
	test_print_roundtrip();
	test_print_secure();
	test_print_colors();
	test_print_long_and_control();
	test_print_map_keys();
	test_print_without_names();
	puts("json: ok");
	return 0;
}
