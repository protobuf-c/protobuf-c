/*
 * The text format with the well-known types: ordinary messages in text
 * (Timestamp, Struct...), and Any, which is also written expanded.
 */

#include "t/test-assert.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <protobuf-c/protobuf-c-text.h>
#include "t/json/json-wkt.pb-c.h"
#include "t/json/json.pb-c.h"

#define W_DESC (&json_wkt__w__descriptor)

static const ProtobufCMessageDescriptor *const known[] = {
	&json_wkt__payload__descriptor,
	&json_test__inner__descriptor,
	&google__protobuf__timestamp__descriptor,
	&google__protobuf__any__descriptor,
};
static const ProtobufCJsonDescriptorList list = { sizeof known / sizeof known[0], known };

typedef struct {
	JsonWkt__W *w;
	int calls;
} Got;

static protobuf_c_boolean
keep(const ProtobufCMessage *m, void *data)
{
	Got *g = data;
	size_t len = protobuf_c_message_get_packed_size(m);
	uint8_t *b = malloc(len + 1);

	protobuf_c_message_pack(m, b);
	if (g->w != NULL)
		json_wkt__w__free_unpacked(g->w, NULL);
	g->w = json_wkt__w__unpack(NULL, len, b);
	test_assert(g->w != NULL);
	free(b);
	g->calls++;
	return 1;
}

static int
read_w(const char *text, unsigned flags, int resolver, Got *g, ProtobufCTextError *err)
{
	ProtobufCTextParserOptions o = PROTOBUF_C_TEXT_PARSER_OPTIONS_INIT;

	memset(g, 0, sizeof *g);
	o.descriptor = W_DESC;
	o.on_message = keep;
	o.user_data = g;
	o.flags = flags;
	if (resolver) {
		o.resolve = protobuf_c_json_resolve_in_list;
		o.resolve_data = (void *) &list;
	}
	return protobuf_c_text_parse(&o, text, strlen(text), err);
}

static char *
write_w(const ProtobufCMessage *m, unsigned flags, int resolver)
{
	uint8_t pad[64];
	ProtobufCBufferSimple out = PROTOBUF_C_BUFFER_SIMPLE_INIT(pad);
	ProtobufCTextPrintOptions o = PROTOBUF_C_TEXT_PRINT_OPTIONS_INIT;
	char *rv;

	o.flags = flags;
	if (resolver) {
		o.resolve = protobuf_c_json_resolve_in_list;
		o.resolve_data = (void *) &list;
	}
	test_assert(protobuf_c_text_print(m, (ProtobufCBuffer *) &out, &o));
	rv = malloc(out.len + 1);
	memcpy(rv, out.data, out.len);
	rv[out.len] = '\0';
	PROTOBUF_C_BUFFER_SIMPLE_CLEAR(&out);
	return rv;
}

static void
test_ordinary_messages(void)
{
	Got g;
	ProtobufCTextError err;

	/* the well-known types have no form of their own in text */
	test_assert(read_w("ts { seconds: 1700000000 nanos: 5 } dur { seconds: -1 nanos: -5 } "
		      "i32 { value: 7 } str { value: \"s\" } mask { paths: \"a.b\" paths: \"c\" } "
		      "st { fields { key: \"k\" value { list_value { values { number_value: 1.5 } "
		      "values { null_value: NULL_VALUE } } } } } val { string_value: \"v\" }",
		      0, 0, &g, &err));
	test_assert(g.w->ts->seconds == 1700000000 && g.w->ts->nanos == 5);
	test_assert(g.w->dur->seconds == -1 && g.w->dur->nanos == -5);
	test_assert(g.w->i32->value == 7 && strcmp(g.w->str->value, "s") == 0);
	test_assert(g.w->mask->n_paths == 2 && strcmp(g.w->mask->paths[1], "c") == 0);
	test_assert(g.w->st->n_fields == 1 && g.w->st->fields[0]->value->list_value->n_values == 2);
	test_assert(g.w->val->kind_case == GOOGLE__PROTOBUF__VALUE__KIND_STRING_VALUE);
	json_wkt__w__free_unpacked(g.w, NULL);
	{
		Google__Protobuf__Timestamp ts = GOOGLE__PROTOBUF__TIMESTAMP__INIT;
		uint8_t pad[16];
		ProtobufCBufferSimple out = PROTOBUF_C_BUFFER_SIMPLE_INIT(pad);

		ts.seconds = 5;
		test_assert(protobuf_c_text_print(&ts.base, (ProtobufCBuffer *) &out, NULL));
		test_assert(out.len == 11 && memcmp(out.data, "seconds: 5\n", 11) == 0);
		PROTOBUF_C_BUFFER_SIMPLE_CLEAR(&out);
	}
}

static void
test_any(void)
{
	Got g;
	ProtobufCTextError err;
	JsonWkt__Payload *p;
	char *text, *again;
	static const char expanded[] =
		"any { [type.googleapis.com/json_wkt.Payload] { name: \"nm\" n: 7 } }";

	/* expanded */
	test_assert(read_w(expanded, 0, 1, &g, &err));
	test_assert(strcmp(g.w->any->type_url, "type.googleapis.com/json_wkt.Payload") == 0);
	p = json_wkt__payload__unpack(NULL, g.w->any->value.len, g.w->any->value.data);
	test_assert(p != NULL && strcmp(p->name, "nm") == 0 && p->n == 7);
	json_wkt__payload__free_unpacked(p, NULL);
	/* written expanded, and as it was read */
	text = write_w(&g.w->base, PROTOBUF_C_TEXT_PRINT_EXPAND_ANY | PROTOBUF_C_TEXT_PRINT_SINGLE_LINE, 1);
	test_assert(strcmp(text, "any { [type.googleapis.com/json_wkt.Payload] { name: \"nm\" n: 7 } }") == 0);
	free(text);
	text = write_w(&g.w->base, PROTOBUF_C_TEXT_PRINT_EXPAND_ANY, 1);
	test_assert(strcmp(text, "any {\n  [type.googleapis.com/json_wkt.Payload] {\n    name: \"nm\"\n    n: 7\n  }\n}\n") == 0);
	again = NULL;
	{
		Got g2;

		test_assert(read_w(text, 0, 1, &g2, &err));
		test_assert(g2.w->any->value.len == g.w->any->value.len &&
		       memcmp(g2.w->any->value.data, g.w->any->value.data, g.w->any->value.len) == 0);
		json_wkt__w__free_unpacked(g2.w, NULL);
	}
	free(text);
	(void) again;
	/* not expanded: the raw form, which any parser reads */
	text = write_w(&g.w->base, PROTOBUF_C_TEXT_PRINT_SINGLE_LINE, 0);
	test_assert(strcmp(text, "any { type_url: \"type.googleapis.com/json_wkt.Payload\" value: \"\\n\\002nm\\020\\007\" }") == 0);
	{
		Got g2;

		test_assert(read_w(text, 0, 0, &g2, &err));
		test_assert(g2.w->any->value.len == g.w->any->value.len);
		json_wkt__w__free_unpacked(g2.w, NULL);
	}
	free(text);
	/* with the flag but a type nobody knows, or no resolver: the raw form */
	text = write_w(&g.w->base, PROTOBUF_C_TEXT_PRINT_EXPAND_ANY | PROTOBUF_C_TEXT_PRINT_SINGLE_LINE, 0);
	test_assert(strstr(text, "type_url:") != NULL);
	free(text);
	json_wkt__w__free_unpacked(g.w, NULL);

	/* an Any in an Any, and brackets in odd places */
	test_assert(read_w("any { [x/google.protobuf.Any] { [type.googleapis.com/json_wkt.Payload] { n: 1 } } }",
		      0, 1, &g, &err));
	json_wkt__w__free_unpacked(g.w, NULL);
	test_assert(read_w("any {\n [ type.googleapis.com / json_wkt.Payload ] # c\n { n: 2 } }", 0, 1, &g, &err));
	json_wkt__w__free_unpacked(g.w, NULL);
	test_assert(read_w("any < [t/json_wkt.Payload] < n: 3 > >", 0, 1, &g, &err));
	json_wkt__w__free_unpacked(g.w, NULL);

	/* what cannot be read */
	test_assert(!read_w(expanded, 0, 0, &g, &err) && err.code == PROTOBUF_C_TEXT_ERROR_UNSUPPORTED);
	test_assert(!read_w("any { [t/nobody.Knows] { } }", 0, 1, &g, &err) &&
	       err.code == PROTOBUF_C_TEXT_ERROR_UNSUPPORTED);
	test_assert(!read_w("any { [t/json_wkt.Payload] { n: 1 } [t/json_wkt.Payload] { n: 2 } }", 0, 1, &g, &err) &&
	       err.code == PROTOBUF_C_TEXT_ERROR_DUPLICATE);
	test_assert(!read_w("any { [t/json_wkt.Payload] { n: 1 } type_url: \"x\" }", 0, 1, &g, &err) &&
	       err.code == PROTOBUF_C_TEXT_ERROR_DUPLICATE);
	test_assert(!read_w("any { [t/json_wkt.Payload] { bogus: 1 } }", 0, 1, &g, &err) &&
	       err.code == PROTOBUF_C_TEXT_ERROR_UNKNOWN_FIELD);
	test_assert(!read_w("any { [ext.name]: 1 }", 0, 1, &g, &err) && err.code == PROTOBUF_C_TEXT_ERROR_UNSUPPORTED);
	/* unknown, but ignored */
	test_assert(read_w("any { [t/nobody.Knows] { z: 1 } } i32 { value: 3 }", PROTOBUF_C_TEXT_PARSER_IGNORE_UNKNOWN_FIELDS,
		      1, &g, &err));
	test_assert(g.w->i32->value == 3 && g.w->any != NULL && g.w->any->type_url[0] == '\0');
	json_wkt__w__free_unpacked(g.w, NULL);
}

int
main(void)
{
	test_ordinary_messages();
	test_any();
	puts("text-any: ok");
	return 0;
}
