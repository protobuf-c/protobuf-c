/*
 * The well-known types in the JSON parser and printer: Timestamp, Duration,
 * FieldMask, the wrappers, Struct/Value/ListValue and Any.
 */

#include "t/test-assert.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* what the tests call a pretty write: a bit of the test flags, which the helpers turn into the format */
#define TEST_PRETTY (1u << 31)
#define TEST_FRACTURED (1u << 30)

#include <protobuf-c/protobuf-c-json.h>
#include "t/json/json-wkt.pb-c.h"
#include "t/json/json.pb-c.h"

#define W_DESC (&json_wkt__w__descriptor)

typedef struct {
	int n;
	ProtobufCMessage *msg;		/* a copy of the last message */
} Got;

static protobuf_c_boolean
got_cb(const ProtobufCMessage *m, void *user_data)
{
	Got *g = user_data;
	size_t len = protobuf_c_message_get_packed_size(m);
	uint8_t *buf = malloc(len ? len : 1);

	protobuf_c_message_pack(m, buf);
	if (g->msg != NULL)
		protobuf_c_message_free_unpacked(g->msg, NULL);
	g->msg = protobuf_c_message_unpack(m->descriptor, NULL, len, buf);
	test_assert(g->msg != NULL);
	free(buf);
	g->n++;
	return 1;
}

static const ProtobufCMessageDescriptor *const known[] = {
	&json_wkt__payload__descriptor,
	&json_test__inner__descriptor,
	&google__protobuf__timestamp__descriptor,
	&google__protobuf__duration__descriptor,
	&google__protobuf__int32_value__descriptor,
	&google__protobuf__value__descriptor,
	&google__protobuf__struct__descriptor,
	&google__protobuf__list_value__descriptor,
	&google__protobuf__any__descriptor,
	&google__protobuf__empty__descriptor,
	&google__protobuf__field_mask__descriptor,
};
static const ProtobufCJsonDescriptorList list = {
	sizeof known / sizeof known[0], known
};

/* Read `text` (cut into `chunk` byte pieces) as `desc`; the error code. */
static ProtobufCJsonErrorCode
read_as(const ProtobufCMessageDescriptor *desc, const char *text, size_t chunk,
	Got *g)
{
	ProtobufCJsonParserOptions o = PROTOBUF_C_JSON_PARSER_OPTIONS_INIT;
	ProtobufCJsonParser *r;
	size_t len = strlen(text), i;
	ProtobufCJsonErrorCode code;
	int ok = 1;

	o.descriptor = desc;
	o.on_message = got_cb;
	o.user_data = g;
	o.resolve = protobuf_c_json_resolve_in_list;
	o.resolve_data = (void *) &list;
	r = protobuf_c_json_parser_new(&o);
	test_assert(r != NULL);
	if (chunk == 0)
		chunk = len ? len : 1;
	for (i = 0; ok && i < len; i += chunk)
		ok = protobuf_c_json_parser_feed(r, text + i,
						 len - i < chunk ? len - i : chunk);
	if (ok)
		ok = protobuf_c_json_parser_finish(r);
	code = protobuf_c_json_parser_error(r)->code;
	test_assert(ok == (code == PROTOBUF_C_JSON_ERROR_NONE));
	protobuf_c_json_parser_free(r);
	return code;
}

static JsonWkt__W *
read_ok(const char *text, Got *g)
{
	size_t chunks[] = { 0, 1, 5 };
	size_t k;

	for (k = 0; k < 3; k++) {
		memset(g, 0, sizeof *g);
		if (read_as(W_DESC, text, chunks[k], g) != PROTOBUF_C_JSON_ERROR_NONE) {
			fprintf(stderr, "read failed: %s\n", text);
			test_assert(0);
		}
	}
	return (JsonWkt__W *) g->msg;
}

static ProtobufCJsonErrorCode
read_err(const char *text)
{
	Got g = { 0 };
	ProtobufCJsonErrorCode a = read_as(W_DESC, text, 0, &g), b;

	test_assert(a != PROTOBUF_C_JSON_ERROR_NONE && g.n == 0);
	b = read_as(W_DESC, text, 1, &g);
	test_assert(a == b);
	return a;
}

static char *
write_with(const ProtobufCMessage *m, unsigned flags)
{
	uint8_t pad[64];
	ProtobufCBufferSimple out = PROTOBUF_C_BUFFER_SIMPLE_INIT(pad);
	ProtobufCJsonPrintOptions o = PROTOBUF_C_JSON_PRINT_OPTIONS_INIT;
	char *rv = NULL;

	o.flags = flags & ~(TEST_PRETTY | TEST_FRACTURED);
	o.format = (flags & TEST_FRACTURED) ? PROTOBUF_C_JSON_PRINT_FORMAT_FRACTURED :
		   (flags & TEST_PRETTY) ? PROTOBUF_C_JSON_PRINT_FORMAT_PRETTY : PROTOBUF_C_JSON_PRINT_FORMAT_COMPACT;
	o.resolve = protobuf_c_json_resolve_in_list;
	o.resolve_data = (void *) &list;
	if (protobuf_c_json_print(m, (ProtobufCBuffer *) &out, &o)) {
		rv = malloc(out.len + 1);
		memcpy(rv, out.data, out.len);
		rv[out.len] = '\0';
	}
	PROTOBUF_C_BUFFER_SIMPLE_CLEAR(&out);
	return rv;
}

static void
expect_written(const ProtobufCMessage *m, unsigned flags, const char *want)
{
	char *got = write_with(m, flags);

	if (got == NULL || strcmp(got, want) != 0) {
		fprintf(stderr, "write mismatch:\n got: %s\nwant: %s\n",
			got ? got : "(failed)", want);
		test_assert(0);
	}
	free(got);
}

/* The same bytes after writing and reading back. */
static void
expect_roundtrip(const char *text, unsigned flags)
{
	Got g1 = { 0 }, g2 = { 0 };
	JsonWkt__W *a = read_ok(text, &g1);
	char *written = write_with(&a->base, flags);
	size_t la, lb;
	uint8_t *pa, *pb;

	test_assert(written != NULL);
	{
		JsonWkt__W *b = read_ok(written, &g2);

		la = protobuf_c_message_get_packed_size(&a->base);
		lb = protobuf_c_message_get_packed_size(&b->base);
		pa = malloc(la + 1);
		pb = malloc(lb + 1);
		protobuf_c_message_pack(&a->base, pa);
		protobuf_c_message_pack(&b->base, pb);
		if (la != lb || memcmp(pa, pb, la) != 0) {
			fprintf(stderr, "roundtrip mismatch: %s\n -> %s\n", text, written);
			test_assert(0);
		}
	}
	free(pa);
	free(pb);
	free(written);
	protobuf_c_message_free_unpacked(g1.msg, NULL);
	protobuf_c_message_free_unpacked(g2.msg, NULL);
}

static void
test_timestamp(void)
{
	Got g = { 0 };
	JsonWkt__W *w;

	w = read_ok("{\"ts\":\"1970-01-01T00:00:00Z\"}", &g);
	test_assert(w->ts != NULL && w->ts->seconds == 0 && w->ts->nanos == 0);
	protobuf_c_message_free_unpacked(g.msg, NULL);
	w = read_ok("{\"ts\":\"2026-11-28T17:07:50.5Z\"}", &g);
	test_assert(w->ts->seconds == 1795885670 && w->ts->nanos == 500000000);
	expect_written(&w->base, 0, "{\"ts\":\"2026-11-28T17:07:50.500Z\"}");
	protobuf_c_message_free_unpacked(g.msg, NULL);
	/* offsets, fractions of all lengths, the ends of the range, leap years */
	w = read_ok("{\"ts\":\"2026-11-28T09:07:50.123456789-08:00\"}", &g);
	test_assert(w->ts->seconds == 1795885670 && w->ts->nanos == 123456789);
	expect_written(&w->base, 0, "{\"ts\":\"2026-11-28T17:07:50.123456789Z\"}");
	protobuf_c_message_free_unpacked(g.msg, NULL);
	w = read_ok("{\"ts\":\"0001-01-01T00:00:00Z\"}", &g);
	test_assert(w->ts->seconds == -62135596800LL);
	expect_written(&w->base, 0, "{\"ts\":\"0001-01-01T00:00:00Z\"}");
	protobuf_c_message_free_unpacked(g.msg, NULL);
	w = read_ok("{\"ts\":\"9999-12-31T23:59:59.999999Z\"}", &g);
	test_assert(w->ts->seconds == 253402300799LL && w->ts->nanos == 999999000);
	expect_written(&w->base, 0, "{\"ts\":\"9999-12-31T23:59:59.999999Z\"}");
	protobuf_c_message_free_unpacked(g.msg, NULL);
	w = read_ok("{\"ts\":\"2000-02-29T12:00:00+01:30\"}", &g);
	test_assert(w->ts->seconds == 951820200);
	protobuf_c_message_free_unpacked(g.msg, NULL);
	w = read_ok("{\"ts\":\"1969-12-31T23:59:59.5Z\"}", &g);
	test_assert(w->ts->seconds == -1 && w->ts->nanos == 500000000);
	protobuf_c_message_free_unpacked(g.msg, NULL);

	test_assert(read_err("{\"ts\":\"2026-11-28 17:07:50Z\"}") == PROTOBUF_C_JSON_ERROR_TYPE);
	test_assert(read_err("{\"ts\":\"2026-11-28T17:07:50\"}") == PROTOBUF_C_JSON_ERROR_TYPE);
	test_assert(read_err("{\"ts\":\"2026-13-28T17:07:50Z\"}") == PROTOBUF_C_JSON_ERROR_RANGE);
	test_assert(read_err("{\"ts\":\"2026-02-29T17:07:50Z\"}") == PROTOBUF_C_JSON_ERROR_RANGE);
	test_assert(read_err("{\"ts\":\"2026-11-28T24:00:00Z\"}") == PROTOBUF_C_JSON_ERROR_RANGE);
	test_assert(read_err("{\"ts\":\"0000-01-01T00:00:00Z\"}") == PROTOBUF_C_JSON_ERROR_RANGE);
	test_assert(read_err("{\"ts\":\"0001-01-01T00:00:00+01:00\"}") == PROTOBUF_C_JSON_ERROR_RANGE);
	test_assert(read_err("{\"ts\":\"2026-11-28T17:07:50.1234567890Z\"}") == PROTOBUF_C_JSON_ERROR_TYPE);
	test_assert(read_err("{\"ts\":5}") == PROTOBUF_C_JSON_ERROR_TYPE);
	test_assert(read_err("{\"ts\":{}}") == PROTOBUF_C_JSON_ERROR_TYPE);

	/* out of range timestamps cannot be written */
	{
		JsonWkt__W v = JSON_WKT__W__INIT;
		Google__Protobuf__Timestamp t = GOOGLE__PROTOBUF__TIMESTAMP__INIT;
		char *s;

		v.ts = &t;
		t.seconds = 253402300800LL;
		test_assert((s = write_with(&v.base, 0)) == NULL);
		t.seconds = 0;
		t.nanos = -1;
		test_assert((s = write_with(&v.base, 0)) == NULL);
		(void) s;
	}
}

static void
test_duration_mask_wrappers(void)
{
	Got g = { 0 };
	JsonWkt__W *w;

	w = read_ok("{\"dur\":\"3.5s\",\"mask\":\"userName,address.city,a.bC\"}", &g);
	test_assert(w->dur->seconds == 3 && w->dur->nanos == 500000000);
	test_assert(w->mask->n_paths == 3 && strcmp(w->mask->paths[0], "user_name") == 0 &&
	       strcmp(w->mask->paths[1], "address.city") == 0 &&
	       strcmp(w->mask->paths[2], "a.b_c") == 0);
	expect_written(&w->base, 0,
		"{\"dur\":\"3.500s\",\"mask\":\"userName,address.city,a.bC\"}");
	protobuf_c_message_free_unpacked(g.msg, NULL);

	w = read_ok("{\"dur\":\"-1.000000001s\"}", &g);
	test_assert(w->dur->seconds == -1 && w->dur->nanos == -1);
	expect_written(&w->base, 0, "{\"dur\":\"-1.000000001s\"}");
	protobuf_c_message_free_unpacked(g.msg, NULL);
	w = read_ok("{\"dur\":\"-0.5s\"}", &g);
	test_assert(w->dur->seconds == 0 && w->dur->nanos == -500000000);
	expect_written(&w->base, 0, "{\"dur\":\"-0.500s\"}");
	protobuf_c_message_free_unpacked(g.msg, NULL);
	w = read_ok("{\"dur\":\"315576000000s\",\"mask\":\"\"}", &g);
	test_assert(w->dur->seconds == 315576000000LL && w->mask != NULL &&
	       w->mask->n_paths == 0);
	protobuf_c_message_free_unpacked(g.msg, NULL);
	test_assert(read_err("{\"dur\":\"315576000001s\"}") == PROTOBUF_C_JSON_ERROR_RANGE);
	test_assert(read_err("{\"dur\":\"1\"}") == PROTOBUF_C_JSON_ERROR_TYPE);
	test_assert(read_err("{\"dur\":\"1.s\"}") == PROTOBUF_C_JSON_ERROR_TYPE);
	test_assert(read_err("{\"dur\":\"s\"}") == PROTOBUF_C_JSON_ERROR_TYPE);
	test_assert(read_err("{\"mask\":\"snake_case\"}") == PROTOBUF_C_JSON_ERROR_TYPE);

	/* wrappers: the bare value, null is unset */
	w = read_ok("{\"i32\":-5,\"u32\":7,\"i64\":\"-9\",\"u64\":\"9\",\"flt\":1.5,"
		    "\"dbl\":\"NaN\",\"flag\":false,\"str\":\"s\",\"data\":\"AQI=\"}", &g);
	test_assert(w->i32->value == -5 && w->u32->value == 7 && w->i64->value == -9 &&
	       w->u64->value == 9 && w->flt->value == 1.5f && isnan(w->dbl->value) &&
	       w->flag != NULL && !w->flag->value && strcmp(w->str->value, "s") == 0 &&
	       w->data->value.len == 2);
	/* an unset field and a wrapper of the default value differ */
	expect_written(&w->base, 0,
		"{\"i32\":-5,\"u32\":7,\"i64\":\"-9\",\"u64\":\"9\",\"flt\":1.5,"
		"\"dbl\":\"NaN\",\"flag\":false,\"str\":\"s\",\"data\":\"AQI=\"}");
	protobuf_c_message_free_unpacked(g.msg, NULL);
	w = read_ok("{\"i32\":null,\"str\":\"\",\"flag\":true}", &g);
	test_assert(w->i32 == NULL && w->str != NULL && w->str->value[0] == '\0');
	expect_written(&w->base, 0, "{\"flag\":true,\"str\":\"\"}");
	protobuf_c_message_free_unpacked(g.msg, NULL);
	test_assert(read_err("{\"i32\":\"x\"}") == PROTOBUF_C_JSON_ERROR_TYPE);
	test_assert(read_err("{\"i32\":1.5}") == PROTOBUF_C_JSON_ERROR_RANGE);
	test_assert(read_err("{\"flag\":1}") == PROTOBUF_C_JSON_ERROR_TYPE);
	test_assert(read_err("{\"i32\":{\"value\":1}}") == PROTOBUF_C_JSON_ERROR_TYPE);
}

static void
test_struct_value(void)
{
	static const char text[] =
		"{\"st\":{\"a\":1,\"b\":\"two\",\"c\":[true,null,{\"d\":{}}],\"e\":null},"
		"\"val\":[1,2,{\"x\":false}],"
		"\"list\":[\"a\",[],{}],"
		"\"vals\":[3,null,\"s\",[1]],"
		"\"nothing\":null,"
		"\"eitherVal\":null}";
	Got g = { 0 };
	JsonWkt__W *w = read_ok(text, &g);
	size_t i;

	test_assert(w->st != NULL && w->st->n_fields == 4);
	for (i = 0; i < w->st->n_fields; i++) {
		const char *k = w->st->fields[i]->key;
		Google__Protobuf__Value *v = w->st->fields[i]->value;

		if (strcmp(k, "a") == 0) {
			test_assert(v->kind_case == GOOGLE__PROTOBUF__VALUE__KIND_NUMBER_VALUE &&
			       v->number_value == 1);
		} else if (strcmp(k, "b") == 0) {
			test_assert(v->kind_case == GOOGLE__PROTOBUF__VALUE__KIND_STRING_VALUE &&
			       strcmp(v->string_value, "two") == 0);
		} else if (strcmp(k, "c") == 0) {
			test_assert(v->kind_case == GOOGLE__PROTOBUF__VALUE__KIND_LIST_VALUE &&
			       v->list_value->n_values == 3 &&
			       v->list_value->values[0]->kind_case ==
			       GOOGLE__PROTOBUF__VALUE__KIND_BOOL_VALUE &&
			       v->list_value->values[1]->kind_case ==
			       GOOGLE__PROTOBUF__VALUE__KIND_NULL_VALUE &&
			       v->list_value->values[2]->kind_case ==
			       GOOGLE__PROTOBUF__VALUE__KIND_STRUCT_VALUE);
		} else {
			test_assert(strcmp(k, "e") == 0 &&
			       v->kind_case == GOOGLE__PROTOBUF__VALUE__KIND_NULL_VALUE);
		}
	}
	test_assert(w->val->kind_case == GOOGLE__PROTOBUF__VALUE__KIND_LIST_VALUE);
	test_assert(w->list->n_values == 3);
	test_assert(w->n_vals == 4 &&
	       w->vals[1]->kind_case == GOOGLE__PROTOBUF__VALUE__KIND_NULL_VALUE);
	test_assert(w->either_case == JSON_WKT__W__EITHER_EITHER_VAL &&
	       w->either_val->kind_case == GOOGLE__PROTOBUF__VALUE__KIND_NULL_VALUE);
	protobuf_c_message_free_unpacked(g.msg, NULL);

	expect_roundtrip(text, 0);
	expect_roundtrip(text, TEST_PRETTY);
	expect_roundtrip(text, TEST_FRACTURED);

	/* what is written */
	w = read_ok("{\"val\":{\"k\":[1.5,\"x\",true,null]}}", &g);
	expect_written(&w->base, 0, "{\"val\":{\"k\":[1.5,\"x\",true,null]}}");
	protobuf_c_message_free_unpacked(g.msg, NULL);
	w = read_ok("{\"val\":3,\"nothing\":null,\"vals\":[{}, []]}", &g);
	expect_written(&w->base, 0,
		"{\"val\":3,\"vals\":[{},[]]}");
	protobuf_c_message_free_unpacked(g.msg, NULL);

	/* a number that JSON cannot have */
	{
		JsonWkt__W v = JSON_WKT__W__INIT;
		Google__Protobuf__Value val = GOOGLE__PROTOBUF__VALUE__INIT;
		char *s;

		v.val = &val;
		val.kind_case = GOOGLE__PROTOBUF__VALUE__KIND_NUMBER_VALUE;
		val.number_value = NAN;
		test_assert((s = write_with(&v.base, 0)) == NULL);
		val.number_value = INFINITY;
		test_assert((s = write_with(&v.base, 0)) == NULL);
		(void) s;
	}

	/* Struct at the top level is a JSON object */
	{
		Got t = { 0 };
		Google__Protobuf__Struct *st;

		test_assert(read_as(&google__protobuf__struct__descriptor,
			       "{\"a\":[1,{\"b\":null}]}", 3, &t) ==
		       PROTOBUF_C_JSON_ERROR_NONE);
		st = (Google__Protobuf__Struct *) t.msg;
		test_assert(st->n_fields == 1);
		expect_written(&st->base, 0, "{\"a\":[1,{\"b\":null}]}");
		protobuf_c_message_free_unpacked(t.msg, NULL);
		/* but a Timestamp cannot be */
		test_assert(read_as(&google__protobuf__timestamp__descriptor, "{}", 0, &t) ==
		       PROTOBUF_C_JSON_ERROR_UNSUPPORTED);
	}
}

static void
test_any(void)
{
	static const char text[] =
		"{\"any\":{\"@type\":\"type.googleapis.com/json_wkt.Payload\","
		"\"name\":\"nm\",\"n\":7}}";
	Got g = { 0 };
	JsonWkt__W *w = read_ok(text, &g);
	JsonWkt__Payload *p;

	test_assert(w->any != NULL &&
	       strcmp(w->any->type_url, "type.googleapis.com/json_wkt.Payload") == 0);
	p = json_wkt__payload__unpack(NULL, w->any->value.len, w->any->value.data);
	test_assert(p != NULL && strcmp(p->name, "nm") == 0 && p->n == 7);
	json_wkt__payload__free_unpacked(p, NULL);
	expect_written(&w->base, 0,
		"{\"any\":{\"@type\":\"type.googleapis.com/json_wkt.Payload\","
		"\"name\":\"nm\",\"n\":7}}");
	expect_written(&w->base, TEST_PRETTY,
		"{\n  \"any\": {\n    \"@type\": \"type.googleapis.com/json_wkt.Payload\",\n"
		"    \"name\": \"nm\",\n    \"n\": 7\n  }\n}");
	/* the secure flag (the copy of the embedded message is wiped) changes
	 * nothing about the output */
	expect_written(&w->base, PROTOBUF_C_JSON_PRINT_SECURE,
		"{\"any\":{\"@type\":\"type.googleapis.com/json_wkt.Payload\","
		"\"name\":\"nm\",\"n\":7}}");
	protobuf_c_message_free_unpacked(g.msg, NULL);

	/* "@type" first, then the members of the type; and an empty Any */
	w = read_ok("{\"any\":{\"@type\":\"x/json_wkt.Payload\",\"n\":1},"
		    "\"empty\":{}}", &g);
	p = json_wkt__payload__unpack(NULL, w->any->value.len, w->any->value.data);
	test_assert(p != NULL && p->n == 1);
	json_wkt__payload__free_unpacked(p, NULL);
	test_assert(w->empty != NULL);
	protobuf_c_message_free_unpacked(g.msg, NULL);
	w = read_ok("{\"any\":{}}", &g);
	test_assert(w->any != NULL && w->any->type_url[0] == '\0' && w->any->value.len == 0);
	expect_written(&w->base, 0, "{\"any\":{}}");
	protobuf_c_message_free_unpacked(g.msg, NULL);

	/* types with a special form go in "value" */
	expect_roundtrip("{\"any\":{\"@type\":\"t/google.protobuf.Timestamp\","
			 "\"value\":\"2026-11-28T17:07:50Z\"}}", 0);
	expect_roundtrip("{\"any\":{\"@type\":\"t/google.protobuf.Struct\","
			 "\"value\":{\"a\":[1,null]}}}", 0);
	/* (an @type that is not the first member is an error: the type is needed to read what comes before it) */
	test_assert(read_err("{\"any\":{\"n\":1,\"@type\":\"x/json_wkt.Payload\"}}") ==
		    PROTOBUF_C_JSON_ERROR_TYPE);
	expect_roundtrip("{\"any\":{\"@type\":\"t/google.protobuf.Int32Value\","
			 "\"value\":5}}", TEST_PRETTY);
	w = read_ok("{\"any\":{\"@type\":\"t/google.protobuf.Duration\","
		    "\"value\":\"1.5s\"}}", &g);
	expect_written(&w->base, 0,
		"{\"any\":{\"@type\":\"t/google.protobuf.Duration\",\"value\":\"1.500s\"}}");
	protobuf_c_message_free_unpacked(g.msg, NULL);
	/* an Any in an Any */
	expect_roundtrip("{\"any\":{\"@type\":\"t/google.protobuf.Any\",\"value\":"
			 "{\"@type\":\"t/json_wkt.Payload\",\"n\":3}}}", 0);

	test_assert(read_err("{\"any\":{\"n\":1}}") == PROTOBUF_C_JSON_ERROR_TYPE);
	test_assert(read_err("{\"any\":{\"@type\":\"t/unknown.Type\"}}") ==
	       PROTOBUF_C_JSON_ERROR_UNSUPPORTED);
	test_assert(read_err("{\"any\":{\"@type\":\"nope\"}}") == PROTOBUF_C_JSON_ERROR_TYPE);
	test_assert(read_err("{\"any\":{\"@type\":\"t/json_wkt.Payload\",\"bogus\":1}}") ==
	       PROTOBUF_C_JSON_ERROR_UNKNOWN_FIELD);
	test_assert(read_err("{\"any\":{\"@type\":\"t/google.protobuf.Duration\"}}") ==
	       PROTOBUF_C_JSON_ERROR_TYPE);
	test_assert(read_err("{\"any\":{\"@type\":\"t/google.protobuf.Duration\","
			"\"value\":\"1s\",\"extra\":1}}") ==
	       PROTOBUF_C_JSON_ERROR_UNKNOWN_FIELD);
	test_assert(read_err("{\"any\":{\"@type\":\"a/json_wkt.Payload\",\"@type\":\"b/x\"}}") ==
	       PROTOBUF_C_JSON_ERROR_DUPLICATE);

	/* without a resolver an Any that holds something cannot be read */
	{
		ProtobufCJsonParserOptions o = PROTOBUF_C_JSON_PARSER_OPTIONS_INIT;
		ProtobufCJsonParser *r;
		Got t = { 0 };
		const char *s = "{\"any\":{\"@type\":\"t/json_wkt.Payload\"}}";

		o.descriptor = W_DESC;
		o.on_message = got_cb;
		o.user_data = &t;
		r = protobuf_c_json_parser_new(&o);
		test_assert(!protobuf_c_json_parser_feed(r, s, strlen(s)));
		test_assert(protobuf_c_json_parser_error(r)->code ==
		       PROTOBUF_C_JSON_ERROR_UNSUPPORTED);
		protobuf_c_json_parser_free(r);
	}
	/* nor written */
	{
		JsonWkt__W v = JSON_WKT__W__INIT;
		Google__Protobuf__Any any = GOOGLE__PROTOBUF__ANY__INIT;
		uint8_t pad[64];
		ProtobufCBufferSimple out = PROTOBUF_C_BUFFER_SIMPLE_INIT(pad);

		any.type_url = "t/json_wkt.Payload";
		v.any = &any;
		test_assert(!protobuf_c_json_print(&v.base, (ProtobufCBuffer *) &out, NULL));
		PROTOBUF_C_BUFFER_SIMPLE_CLEAR(&out);
		any.type_url = "t/nobody.Knows";
		test_assert(write_with(&v.base, 0) == NULL);
	}
}

static void
test_containers_and_roundtrips(void)
{
	Got g = { 0 };
	JsonWkt__W *w;

	w = read_ok("{\"tss\":[\"2026-11-28T17:07:50Z\",\"1970-01-01T00:00:01.5Z\"],"
		    "\"durs\":{\"a\":\"1s\",\"b\":\"-2.5s\"},\"eitherStr\":\"s\"}", &g);
	test_assert(w->n_tss == 2 && w->tss[1]->seconds == 1 && w->n_durs == 2);
	expect_written(&w->base, 0,
		"{\"tss\":[\"2026-11-28T17:07:50Z\",\"1970-01-01T00:00:01.500Z\"],"
		"\"durs\":{\"a\":\"1s\",\"b\":\"-2.500s\"},\"eitherStr\":\"s\"}");
	protobuf_c_message_free_unpacked(g.msg, NULL);
	test_assert(read_err("{\"tss\":[null]}") == PROTOBUF_C_JSON_ERROR_TYPE);
	test_assert(read_err("{\"tss\":[\"bad\"]}") == PROTOBUF_C_JSON_ERROR_TYPE);

	/* the NullValue enum, in a oneof clash */
	test_assert(read_err("{\"eitherStr\":\"s\",\"eitherVal\":1}") ==
	       PROTOBUF_C_JSON_ERROR_ONEOF);

	{
		static const char all[] =
			"{\"ts\":\"2026-11-28T17:07:50.25Z\",\"dur\":\"10.5s\","
			"\"mask\":\"a,bC.dE\",\"i32\":1,\"u32\":2,\"i64\":\"3\","
			"\"u64\":\"4\",\"flt\":0.1,\"dbl\":2.5,\"flag\":true,"
			"\"str\":\"x\",\"data\":\"/+8=\",\"st\":{\"q\":{\"r\":[1,2]}},"
			"\"val\":\"v\",\"list\":[1,\"2\",null],"
			"\"any\":{\"@type\":\"t/json_wkt.Payload\",\"name\":\"p\"},"
			"\"empty\":{},\"tss\":[\"2000-01-01T00:00:00Z\"],"
			"\"vals\":[1,[2]],\"durs\":{\"k\":\"0.001s\"},\"nothing\":null}";
		unsigned modes[] = { 0, TEST_PRETTY,
				     PROTOBUF_C_JSON_PRINT_PROTO_NAMES,
				     PROTOBUF_C_JSON_PRINT_EMIT_DEFAULTS,
				     TEST_FRACTURED, TEST_FRACTURED | PROTOBUF_C_JSON_PRINT_EMIT_DEFAULTS };
		size_t k;

		for (k = 0; k < 6; k++)
			expect_roundtrip(all, modes[k]);
	}
}

int
main(void)
{
	test_timestamp();
	test_duration_mask_wrappers();
	test_struct_value();
	test_any();
	test_containers_and_roundtrips();
	puts("json-wkt: ok");
	return 0;
}
