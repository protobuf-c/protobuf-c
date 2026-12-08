/*
 * Tests for the YAML printer (protobuf-c-yaml.h).
 */

#include "t/test-assert.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <protobuf-c/protobuf-c-yaml.h>
#include "t/json/json.pb-c.h"

static void
check_(const ProtobufCMessage *m, unsigned flags, const char *expected, int line)
{
	ProtobufCYamlPrintOptions o = PROTOBUF_C_YAML_PRINT_OPTIONS_INIT;
	uint8_t pad[16];
	ProtobufCBufferSimple b = PROTOBUF_C_BUFFER_SIMPLE_INIT(pad);

	o.flags = flags;
	test_assert(protobuf_c_yaml_print(m, &b.base, &o));
	if (b.len != strlen(expected) || memcmp(b.data, expected, b.len) != 0) {
		fprintf(stderr, "line %d: got:\n%.*s\nexpected:\n%s\n", line,
			(int) b.len, (const char *) b.data, expected);
		abort();
	}
	PROTOBUF_C_BUFFER_SIMPLE_CLEAR(&b);
}
#define check(m, flags, expected) check_((m), (flags), (expected), __LINE__)

static void
test_layout(void)
{
	JsonTest__All a = JSON_TEST__ALL__INIT;
	JsonTest__Inner in = JSON_TEST__INNER__INIT, empty = JSON_TEST__INNER__INIT;
	JsonTest__Inner *inners[2] = { &in, &empty };
	JsonTest__All__ByIdEntry entry = JSON_TEST__ALL__BY_ID_ENTRY__INIT;
	JsonTest__All__ByIdEntry *entries[1] = { &entry };
	int32_t ints[2] = { 1, -2 };
	JsonTest__Color colors[2] = { JSON_TEST__COLOR__GREEN, (JsonTest__Color) 77 };

	check(&a.base, 0, "{}\n");
	check(&a.base, PROTOBUF_C_YAML_PRINT_DOCUMENT_START, "---\n{}\n");

	in.name = "x";
	in.value = 3;
	a.i64 = -5;
	a.flag = 1;
	a.inner = &in;
	a.ints = ints;
	a.n_ints = 2;
	a.inners = inners;
	a.n_inners = 2;
	a.colors = colors;
	a.n_colors = 2;
	entry.key = 7;
	entry.value = &empty;
	a.by_id = entries;
	a.n_by_id = 1;
	a.snake_case_name = "plain text";
	check(&a.base, 0,
	      "i64: -5\n"
	      "flag: true\n"
	      "inner:\n"
	      "  name: x\n"
	      "  value: 3\n"
	      "ints:\n"
	      "- 1\n"
	      "- -2\n"
	      "inners:\n"
	      "- name: x\n"
	      "  value: 3\n"
	      "- {}\n"
	      "colors:\n"
	      "- GREEN\n"
	      "- 77\n"
	      "byId:\n"
	      "  7: {}\n"
	      "snakeCaseName: plain text\n");
}

static void
test_flags(void)
{
	JsonTest__All a = JSON_TEST__ALL__INIT;

	a.color = JSON_TEST__COLOR__RED;
	a.snake_case_name = "\xc3\xa9\xf0\x9f\x98\x80";
	check(&a.base, 0, "color: RED\nsnakeCaseName: \xc3\xa9\xf0\x9f\x98\x80\n");
	check(&a.base, PROTOBUF_C_YAML_PRINT_PROTO_NAMES |
	      PROTOBUF_C_YAML_PRINT_ENUMS_AS_NUMBERS | PROTOBUF_C_YAML_PRINT_ASCII,
	      "color: 1\nsnake_case_name: \"\\xe9\\U0001f600\"\n");
}

static void
test_strings(void)
{
	static const struct {
		const char *in, *out;
	} cases[] = {
		{ "hello world", "hello world" },
		{ "a:b#c", "a:b#c" },
		{ "/usr/lib", "/usr/lib" },
		{ "_x [1], {2}", "_x [1], {2}" },
		{ "a: b", "\"a: b\"" },
		{ "a #b", "\"a #b\"" },
		{ "a:", "\"a:\"" },
		{ "a ", "\"a \"" },
		{ " a", "\" a\"" },
		{ "-a", "\"-a\"" },
		{ "12", "\"12\"" },
		{ "1.5", "\"1.5\"" },
		{ ".inf", "\".inf\"" },
		{ "2001-01-01", "\"2001-01-01\"" },
		{ "true", "\"true\"" },
		{ "No", "\"No\"" },
		{ "NULL", "\"NULL\"" },
		{ "~", "\"~\"" },
		{ "nulls", "nulls" },
		{ "a\nb\tc\"\\", "\"a\\nb\\tc\\\"\\\\\"" },
		{ "a\001\177", "\"a\\x01\\x7f\"" },
		{ "a\xc2\x85\xe2\x80\xa8", "\"a\\x85\\u2028\"" },
	};
	size_t i;

	for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
		JsonTest__All a = JSON_TEST__ALL__INIT;
		char expected[100];

		a.snake_case_name = (char *) cases[i].in;
		snprintf(expected, sizeof expected, "snakeCaseName: %s\n", cases[i].out);
		check(&a.base, 0, expected);
	}
}

static void
test_numbers(void)
{
	JsonTest__All a = JSON_TEST__ALL__INIT;
	double d[6] = { 1e100, 2.5e-8, 0.5, NAN, INFINITY, -INFINITY };
	ProtobufCYamlPrintOptions o = PROTOBUF_C_YAML_PRINT_OPTIONS_INIT;
	static const unsigned bad[][2] = { { 0, 0 }, { 1, 3 }, { 2, 0 }, { 0, 2 } };
	uint8_t pad[256];
	unsigned minor, i;

	a.u64 = UINT64_MAX;
	a.dbls = d;
	a.n_dbls = 6;
	for (minor = 0; minor <= 2; minor++) {
		ProtobufCBufferSimple b = PROTOBUF_C_BUFFER_SIMPLE_INIT(pad);
		const char *expected = minor == 2 ?
			"u64: 18446744073709551615\n"
			"dbls:\n- 1e+100\n- 2.5e-08\n- 0.5\n- .nan\n- .inf\n- -.inf\n" :
			"u64: 18446744073709551615\n"
			"dbls:\n- 1.0e+100\n- 2.5e-08\n- 0.5\n- .nan\n- .inf\n- -.inf\n";

		o.version_minor = minor;
		test_assert(protobuf_c_yaml_print(&a.base, &b.base, &o));
		test_assert(b.len == strlen(expected) &&
			    memcmp(b.data, expected, b.len) == 0);
		PROTOBUF_C_BUFFER_SIMPLE_CLEAR(&b);
	}
	check(&a.base, 0, "u64: 18446744073709551615\n"
	      "dbls:\n- 1e+100\n- 2.5e-08\n- 0.5\n- .nan\n- .inf\n- -.inf\n");

	for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
		ProtobufCBufferSimple b = PROTOBUF_C_BUFFER_SIMPLE_INIT(pad);

		o.version_major = bad[i][0];
		o.version_minor = bad[i][1];
		test_assert(!protobuf_c_yaml_print(&a.base, &b.base, &o));
		test_assert(b.len == 0);
	}
}

static void
test_bytes(void)
{
	/* base64 is quoted where it could be taken for something else */
	static const struct {
		const char *in, *out;
	} cases[] = {
		{ "", "{}\n" },
		{ "hello", "data: aGVsbG8=\n" },
		{ "\x9e\xe9\x65", "data: \"null\"\n" },
		{ "\xd7\x6d\xf8", "data: \"1234\"\n" },
	};
	size_t i;

	for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
		JsonTest__All a = JSON_TEST__ALL__INIT;

		a.data.data = (uint8_t *) cases[i].in;
		a.data.len = strlen(cases[i].in);
		check(&a.base, 0, cases[i].out);
	}
}

static void
test_long_key(void)
{
	JsonTest__All a = JSON_TEST__ALL__INIT;
	JsonTest__All__CountsEntry entry = JSON_TEST__ALL__COUNTS_ENTRY__INIT;
	JsonTest__All__CountsEntry *entries[1] = { &entry };
	char key[2001], expected[2100];

	memset(key, 'k', 2000);
	key[2000] = '\0';
	entry.key = key;
	entry.value = 1;
	a.counts = entries;
	a.n_counts = 1;
	snprintf(expected, sizeof expected, "counts:\n  ? %s\n  : 1\n", key);
	check(&a.base, 0, expected);
}

static void
test_failure(void)
{
	JsonTest__All a = JSON_TEST__ALL__INIT;
	uint8_t pad[256];
	ProtobufCBufferSimple b = PROTOBUF_C_BUFFER_SIMPLE_INIT(pad);

	a.str = "\xff";
	test_assert(!protobuf_c_yaml_print(&a.base, &b.base, NULL));
	test_assert(!protobuf_c_yaml_print(NULL, &b.base, NULL));
	PROTOBUF_C_BUFFER_SIMPLE_CLEAR(&b);
}

/* a selected oneof string is written, though it is the field's default */
static void
test_oneof_at_default(void)
{
	JsonTest__All all = JSON_TEST__ALL__INIT;
	uint8_t pad[64];
	ProtobufCBufferSimple out = PROTOBUF_C_BUFFER_SIMPLE_INIT(pad);

	all.choice_case = JSON_TEST__ALL__CHOICE_TEXT;
	all.text = (char *) protobuf_c_empty_string;
	test_assert(protobuf_c_yaml_print(&all.base, (ProtobufCBuffer *) &out, NULL));
	test_assert(out.len >= 5 && memcmp(out.data, "text:", 5) == 0);
	PROTOBUF_C_BUFFER_SIMPLE_CLEAR(&out);
}

int
main(void)
{
	test_layout();
	test_flags();
	test_strings();
	test_numbers();
	test_bytes();
	test_long_key();
	test_failure();
	puts("yaml: ok");
	test_oneof_at_default();
	return 0;
}
