/*
 * Fields that are stored as a ProtobufCBinaryData (the field option
 * represented_as_binary_data) are read and written by the JSON and the text
 * format like the ordinary fields of the same .proto type: the same input
 * gives the same message on the wire, and the same output.
 */

#include "t/test-assert.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <protobuf-c/protobuf-c-json.h>
#include <protobuf-c/protobuf-c-text.h>
#include "t/bd/bd.pb-c.h"
#include "t/bd/bd-proto2.pb-c.h"

#define BIN (&bd_test__bin__descriptor)
#define ORD (&bd_test__ord__descriptor)

typedef struct {
	uint8_t *wire;
	size_t len;
	int n;
} Got;

static protobuf_c_boolean
got_cb(const ProtobufCMessage *m, void *user_data)
{
	Got *g = user_data;

	g->len = protobuf_c_message_get_packed_size(m);
	g->wire = malloc(g->len + 1);
	protobuf_c_message_pack(m, g->wire);
	g->n++;
	return 1;
}

/* Read `text` as JSON (or, if `as_text`, as text format) of type `desc`;
 * returns the message on the wire, or false. */
static int
read_to_wire(const ProtobufCMessageDescriptor *desc, int as_text, const char *text,
	     size_t n, Got *g, char *err, size_t errsize)
{
	int ok;

	memset(g, 0, sizeof *g);
	if (as_text) {
		ProtobufCTextParserOptions o = PROTOBUF_C_TEXT_PARSER_OPTIONS_INIT;
		ProtobufCTextParser *r;

		o.descriptor = desc;
		o.on_message = got_cb;
		o.user_data = g;
		o.flags = PROTOBUF_C_TEXT_PARSER_ALLOW_PARTIAL;
		r = protobuf_c_text_parser_new(&o);
		ok = protobuf_c_text_parser_feed(r, text, n) && protobuf_c_text_parser_finish(r);
		snprintf(err, errsize, "%s", ok ? "" : protobuf_c_text_parser_error(r)->message);
		protobuf_c_text_parser_free(r);
	} else {
		ProtobufCJsonParserOptions o = PROTOBUF_C_JSON_PARSER_OPTIONS_INIT;
		ProtobufCJsonParser *r;

		o.descriptor = desc;
		o.on_message = got_cb;
		o.user_data = g;
		o.flags = PROTOBUF_C_JSON_PARSER_SINGLE_VALUE;
		r = protobuf_c_json_parser_new(&o);
		ok = protobuf_c_json_parser_feed(r, text, n) && protobuf_c_json_parser_finish(r);
		snprintf(err, errsize, "%s", ok ? "" : protobuf_c_json_parser_error(r)->message);
		protobuf_c_json_parser_free(r);
	}
	return ok;
}

/* The message on the wire, written as JSON or text: a malloc'ed string. */
static char *
write_wire(const ProtobufCMessageDescriptor *desc, int as_text, const Got *g)
{
	ProtobufCMessage *m = protobuf_c_message_unpack(desc, NULL, g->len, g->wire);
	uint8_t pad[64];
	ProtobufCBufferSimple out = PROTOBUF_C_BUFFER_SIMPLE_INIT(pad);
	char *s;
	int ok;

	test_assert(m != NULL);
	if (as_text) {
		ProtobufCTextPrintOptions o = PROTOBUF_C_TEXT_PRINT_OPTIONS_INIT;

		o.flags = PROTOBUF_C_TEXT_PRINT_SINGLE_LINE | PROTOBUF_C_TEXT_PRINT_SORT_MAPS;
		ok = protobuf_c_text_print(m, (ProtobufCBuffer *) &out, &o);
	} else {
		ok = protobuf_c_json_print(m, (ProtobufCBuffer *) &out, NULL);
	}
	test_assert(ok);
	s = malloc(out.len + 1);
	memcpy(s, out.data, out.len);
	s[out.len] = 0;
	PROTOBUF_C_BUFFER_SIMPLE_CLEAR(&out);
	protobuf_c_message_free_unpacked(m, NULL);
	return s;
}

/* The same input as Bin and as Ord: same wire, same output. */
static void
same_both_ways(int as_text, const char *input, const char *expected_output)
{
	Got a, b;
	char err[256], *oa, *ob;

	test_assert(read_to_wire(BIN, as_text, input, strlen(input), &a, err, sizeof err));
	test_assert(read_to_wire(ORD, as_text, input, strlen(input), &b, err, sizeof err));
	test_assert(a.len == b.len && memcmp(a.wire, b.wire, a.len) == 0);
	oa = write_wire(BIN, as_text, &a);
	ob = write_wire(ORD, as_text, &b);
	if (strcmp(oa, ob) != 0 || (expected_output != NULL && strcmp(oa, expected_output) != 0)) {
		fprintf(stderr, "bin: %s\nord: %s\nwant: %s\n", oa, ob,
			expected_output != NULL ? expected_output : "(same)");
		abort();
	}
	free(oa);
	free(ob);
	free(a.wire);
	free(b.wire);
}

static void
test_same_as_ordinary(void)
{
	/* every kind of field: singular, repeated, oneof, message */
	same_both_ways(0,
		"{\"str\":\"h\\u00e9llo\",\"inner\":{\"x\":5,\"s\":\"in\"},"
		"\"strs\":[\"a\",\"\",\"c\"],\"oStr\":\"chosen\",\"plain\":\"p\","
		"\"inners\":[{\"x\":1},{\"s\":\"z\"},{}],\"counts\":{\"k\":3}}",
		"{\"str\":\"h\xc3\xa9llo\",\"inner\":{\"x\":5,\"s\":\"in\"},"
		"\"strs\":[\"a\",\"\",\"c\"],\"oStr\":\"chosen\",\"plain\":\"p\","
		"\"inners\":[{\"x\":1},{\"s\":\"z\"},{}],\"counts\":{\"k\":3}}");
	same_both_ways(1,
		"str: \"h\\303\\251llo\" inner { x: 5 s: \"in\" } strs: [\"a\", \"\", \"c\"] "
		"o_str: \"chosen\" plain: \"p\" inners { x: 1 } inners { s: \"z\" } inners {} "
		"counts { key: \"k\" value: 3 }",
		NULL);
	/* nothing set */
	same_both_ways(0, "{}", "{}");
	same_both_ways(1, "", NULL);
	/* the other member of the oneof, and null */
	same_both_ways(0, "{\"oInt\":4,\"str\":null}", "{\"oInt\":4}");
}

static void
test_nul_and_utf8(void)
{
	Got g;
	char err[256];
	const char *nul = "{\"str\":\"a\\u0000b\"}";
	const char *bad = "{\"str\":\"\xc3\x28\"}";
	char *out;

	/* a string stored as binary data can hold a NUL, an ordinary one cannot */
	test_assert(read_to_wire(BIN, 0, nul, strlen(nul), &g, err, sizeof err));
	test_assert(g.len == 5 && memcmp(g.wire, "\x0a\x03" "a\0b", 5) == 0);
	out = write_wire(BIN, 0, &g);
	test_assert(strcmp(out, "{\"str\":\"a\\u0000b\"}") == 0);
	free(out);
	free(g.wire);
	test_assert(!read_to_wire(ORD, 0, nul, strlen(nul), &g, err, sizeof err));

	/* invalid UTF-8 is refused, as for any string */
	test_assert(!read_to_wire(BIN, 0, bad, strlen(bad), &g, err, sizeof err));
	test_assert(strstr(err, "UTF-8") != NULL && strstr(err, "str") != NULL);
	test_assert(!read_to_wire(ORD, 0, bad, strlen(bad), &g, err, sizeof err));
}

static void
test_struct_values(void)
{
	/* the C struct holds the bytes: read a message straight into it */
	Got g;
	char err[256];
	const char *text = "{\"str\":\"abc\",\"inner\":{\"x\":9},\"strs\":[\"p\",\"q\"]}";
	BdTest__Bin *m;

	test_assert(read_to_wire(BIN, 0, text, strlen(text), &g, err, sizeof err));
	m = bd_test__bin__unpack(NULL, g.len, g.wire);
	test_assert(m != NULL);
	test_assert(m->str.len == 3 && memcmp(m->str.data, "abc", 3) == 0);
	test_assert(m->n_strs == 2 && m->strs[1].len == 1 && m->strs[1].data[0] == 'q');
	{
		BdTest__Inner *in = bd_test__inner__unpack(NULL, m->inner.len, m->inner.data);

		test_assert(in != NULL && in->x == 9);
		bd_test__inner__free_unpacked(in, NULL);
	}
	bd_test__bin__free_unpacked(m, NULL);
	free(g.wire);
}

static void
test_proto2(void)
{
	Got g;
	char err[256], *out;
	BdTest2__Bin *m;
	const char *json = "{\"r\":\"req\",\"inner\":{\"x\":2}}";
	const char *missing = "{\"opt\":\"x\"}";

	test_assert(read_to_wire(&bd_test2__bin__descriptor, 0, json, strlen(json), &g, err, sizeof err));
	m = bd_test2__bin__unpack(NULL, g.len, g.wire);
	test_assert(m != NULL && m->r.len == 3);
	/* the default is not written, and not set */
	test_assert(!m->has_opt);
	out = write_wire(&bd_test2__bin__descriptor, 0, &g);
	test_assert(strcmp(out, "{\"r\":\"req\",\"inner\":{\"x\":2}}") == 0);
	free(out);
	bd_test2__bin__free_unpacked(m, NULL);
	free(g.wire);

	/* a required field has to be there */
	test_assert(!read_to_wire(&bd_test2__bin__descriptor, 0, missing, strlen(missing), &g, err, sizeof err));
	test_assert(strstr(err, "r") != NULL);
}

int
main(void)
{
	test_same_as_ordinary();
	test_nul_and_utf8();
	test_struct_values();
	test_proto2();
	printf("ok\n");
	return 0;
}
