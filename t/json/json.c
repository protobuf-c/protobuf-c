/*
 * Tests for the streaming JSON reader (protobuf-c-json.h).
 */

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "protobuf-c/protobuf-c-json.h"
#include "t/json/json.pb-c.h"
#include "t/test-optimized.pb-c.h"
#include "t/json/json-proto2.pb-c.h"

#define ALL_DESC	(&json_test__all__descriptor)

/* ---- collecting what the reader says ---- */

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

	assert(c->n < 64);
	protobuf_c_message_pack(m, buf);
	c->msgs[c->n] = protobuf_c_message_unpack(m->descriptor, NULL, len, buf);
	assert(c->msgs[c->n] != NULL);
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
 * everything was accepted; `err` gets the reader's error.
 */
static int
read_text(const ProtobufCMessageDescriptor *desc, unsigned flags,
	  const char *text, size_t len, size_t chunk, Collect *c,
	  ProtobufCJsonError *err)
{
	ProtobufCJsonReaderOptions o = PROTOBUF_C_JSON_READER_OPTIONS_INIT;
	ProtobufCJsonReader *r;
	size_t i;
	int ok = 1;

	o.descriptor = desc;
	o.on_message = collect_cb;
	o.user_data = c;
	o.flags = flags;
	r = protobuf_c_json_reader_new(&o);
	assert(r != NULL);
	if (chunk == 0)
		chunk = len ? len : 1;
	for (i = 0; ok && i < len; i += chunk)
		ok = protobuf_c_json_reader_feed(r, text + i,
						 len - i < chunk ? len - i : chunk);
	if (ok)
		ok = protobuf_c_json_reader_finish(r);
	if (err != NULL)
		*err = *protobuf_c_json_reader_error(r);
	assert(ok == (protobuf_c_json_reader_error(r)->code ==
		      PROTOBUF_C_JSON_ERROR_NONE));
	protobuf_c_json_reader_free(r);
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
	assert(read_text(desc, flags, text, strlen(text), 0, whole, NULL));
	assert(whole->n == n_msgs);
	for (k = 0; k < sizeof chunks / sizeof chunks[0]; k++) {
		Collect c;

		memset(&c, 0, sizeof c);
		assert(read_text(desc, flags, text, strlen(text), chunks[k], &c, NULL));
		assert(c.n == n_msgs);
		for (i = 0; i < n_msgs; i++) {
			size_t la = protobuf_c_message_get_packed_size(whole->msgs[i]);
			size_t lb = protobuf_c_message_get_packed_size(c.msgs[i]);
			uint8_t *a = malloc(la + 1), *b = malloc(lb + 1);

			protobuf_c_message_pack(whole->msgs[i], a);
			protobuf_c_message_pack(c.msgs[i], b);
			assert(la == lb && memcmp(a, b, la) == 0);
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
	assert(!ok);
	collect_clear(&c);
	/* and the same when it arrives a byte at a time */
	{
		ProtobufCJsonError err1;

		ok = read_text(ALL_DESC, flags, text, strlen(text), 1, &c, &err1);
		assert(!ok && err1.code == err.code && err1.offset == err.offset);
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
	assert(m->i32 == 5);
	assert(m->i64 == INT64_MIN);
	assert(m->u32 == 4294967295u);
	assert(m->u64 == UINT64_MAX);
	assert(m->s32 == -3);
	assert(m->s64 == 1000);
	assert(m->f32 == 7);
	assert(m->f64 == 12345678901234567890ull);
	assert(m->sf32 == INT32_MIN);
	assert(m->sf64 == 9007199254740993LL);
	assert(m->flt == 1.5f);
	assert(isinf(m->dbl) && m->dbl < 0);
	assert(m->flag);
	assert(strcmp(m->str, "h\xc3\xa9llo \xf0\x9f\x98\x80 \"q\"\n") == 0);
	assert(m->data.len == 3 && memcmp(m->data.data, "\1\2\3", 3) == 0);
	assert(m->color == JSON_TEST__COLOR__GREEN);
	assert(strcmp(m->snake_case_name, "camel") == 0);
	assert(strcmp(m->renamed, "custom") == 0);
	collect_clear(&c);

	/* the names as written in the .proto work too, so does null */
	assert(READ_CH(ALL_DESC, 0, 0, &c, NULL, "{\"snake_case_name\":\"snake\",\"i32\":null,\"str\":null,\"inner\":null}"));
	m = (JsonTest__All *) c.msgs[0];
	assert(strcmp(m->snake_case_name, "snake") == 0);
	assert(m->i32 == 0 && m->inner == NULL);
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
	assert(m->n_ints == 3 && m->ints[0] == 1 && m->ints[2] == 3);
	assert(m->n_strs == 2 && strcmp(m->strs[1], "b") == 0);
	assert(m->n_inners == 2 && strcmp(m->inners[0]->name, "n1") == 0 &&
	       m->inners[1]->value == 2 && m->inners[1]->name[0] == '\0');
	assert(m->n_colors == 3 && m->colors[1] == JSON_TEST__COLOR__GREEN);
	assert(m->n_blobs == 4 && m->blobs[0].len == 1 && m->blobs[0].data[0] == 0 &&
	       m->blobs[1].len == 2 && m->blobs[2].len == 2 &&
	       m->blobs[2].data[0] == 0xff && m->blobs[2].data[1] == 0xef &&
	       m->blobs[3].len == 0);
	assert(m->n_dbls == 3 && m->dbls[0] == 1 && isnan(m->dbls[1]) &&
	       m->dbls[2] == 2.5);
	assert(m->n_counts == 2);
	for (i = 0; i < m->n_counts; i++) {
		if (strcmp(m->counts[i]->key, "a") == 0)
			assert(m->counts[i]->value == 1);
		else
			assert(strcmp(m->counts[i]->key, "b") == 0 &&
			       m->counts[i]->value == 2);
	}
	assert(m->n_by_id == 2);
	for (i = 0; i < m->n_by_id; i++) {
		if (m->by_id[i]->key == 7)
			assert(strcmp(m->by_id[i]->value->name, "seven") == 0);
		else
			assert(m->by_id[i]->key == -1 && m->by_id[i]->value != NULL);
	}
	assert(m->n_flags == 2);
	for (i = 0; i < m->n_flags; i++)
		assert(strcmp(m->flags[i]->value, m->flags[i]->key ? "yes" : "no") == 0);
	assert(m->choice_case == JSON_TEST__ALL__CHOICE_NESTED);
	assert(strcmp(m->nested->name, "in") == 0);
	collect_clear(&c);

	/* empty containers */
	assert(READ_CH(ALL_DESC, 0, 0, &c, NULL, "{\"ints\":[],\"counts\":{},\"strs\":[ ]}"));
	m = (JsonTest__All *) c.msgs[0];
	assert(m->n_ints == 0 && m->n_counts == 0 && m->n_strs == 0);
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
		assert(read_text(ALL_DESC, 0, big, n, 0, &c, NULL));
		m = (JsonTest__All *) c.msgs[0];
		assert(m->n_ints == 5000 && m->ints[4999] == 4999);
		collect_clear(&c);
		assert(read_text(ALL_DESC, 0, big, n, 100, &c, NULL));
		assert(((JsonTest__All *) c.msgs[0])->n_ints == 5000);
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
	assert(((JsonTest__All *) c.msgs[0])->i32 == 1);
	assert(((JsonTest__All *) c.msgs[1])->i32 == 2);
	assert(((JsonTest__All *) c.msgs[2])->i32 == 3);
	assert(strcmp(((JsonTest__All *) c.msgs[3])->str, "}{\"[") == 0);
	assert(strcmp(((JsonTest__All *) c.msgs[4])->inner->name, "{") == 0);
	collect_clear(&c);

	/* no input at all is fine, unless one value is required */
	assert(READ_CH(ALL_DESC, 0, 0, &c, NULL, "") && c.n == 0);
	assert(READ_CH(ALL_DESC, 0, 0, &c, NULL, " \n ") && c.n == 0);
	assert(error_of("", PROTOBUF_C_JSON_READER_SINGLE_VALUE) ==
	       PROTOBUF_C_JSON_ERROR_INCOMPLETE);
	assert(READ_CH(ALL_DESC, PROTOBUF_C_JSON_READER_SINGLE_VALUE, 0, &c, NULL, " {} \n") && c.n == 1);
	collect_clear(&c);
	assert(error_of("{} {}", PROTOBUF_C_JSON_READER_SINGLE_VALUE) ==
	       PROTOBUF_C_JSON_ERROR_TRAILING);
}

static void
test_errors(void)
{
	Collect c;
	ProtobufCJsonError err;
	const char *text = "{\n  \"i32\": 1,\n  \"bogus\": 2\n}";

	memset(&c, 0, sizeof c);
	assert(!read_text(ALL_DESC, 0, text, strlen(text), 0, &c, &err));
	assert(err.code == PROTOBUF_C_JSON_ERROR_UNKNOWN_FIELD);
	assert(err.line == 3 && err.column == 3);
	assert(err.offset == (uint64_t) (strstr(text, "\"bogus\"") - text));
	assert(strstr(err.message, "bogus") != NULL);
	assert(c.n == 0);		/* nothing is delivered from a bad value */

	assert(error_of("{\"i32\":1,\"i32\":2}", 0) == PROTOBUF_C_JSON_ERROR_DUPLICATE);
	assert(error_of("{\"snake_case_name\":\"a\",\"snakeCaseName\":\"b\"}", 0) ==
	       PROTOBUF_C_JSON_ERROR_DUPLICATE);
	assert(error_of("{\"i32\":\"x\"}", 0) == PROTOBUF_C_JSON_ERROR_TYPE);
	assert(error_of("{\"i32\":1.5}", 0) == PROTOBUF_C_JSON_ERROR_RANGE);
	assert(error_of("{\"i32\":2147483648}", 0) == PROTOBUF_C_JSON_ERROR_RANGE);
	assert(error_of("{\"i32\":-2147483649}", 0) == PROTOBUF_C_JSON_ERROR_RANGE);
	assert(error_of("{\"u32\":-1}", 0) == PROTOBUF_C_JSON_ERROR_RANGE);
	assert(error_of("{\"u64\":18446744073709551616}", 0) == PROTOBUF_C_JSON_ERROR_RANGE);
	assert(error_of("{\"flt\":1e39}", 0) == PROTOBUF_C_JSON_ERROR_RANGE);
	assert(error_of("{\"dbl\":1e999}", 0) == PROTOBUF_C_JSON_ERROR_RANGE);
	assert(error_of("{\"i32\":true}", 0) == PROTOBUF_C_JSON_ERROR_TYPE);
	assert(error_of("{\"flag\":1}", 0) == PROTOBUF_C_JSON_ERROR_TYPE);
	assert(error_of("{\"str\":5}", 0) == PROTOBUF_C_JSON_ERROR_TYPE);
	assert(error_of("{\"inner\":[]}", 0) == PROTOBUF_C_JSON_ERROR_TYPE);
	assert(error_of("{\"ints\":5}", 0) == PROTOBUF_C_JSON_ERROR_TYPE);
	assert(error_of("{\"ints\":[null]}", 0) == PROTOBUF_C_JSON_ERROR_TYPE);
	assert(error_of("{\"counts\":{\"a\":\"x\"}}", 0) == PROTOBUF_C_JSON_ERROR_TYPE);
	assert(error_of("{\"byId\":{\"abc\":{}}}", 0) == PROTOBUF_C_JSON_ERROR_TYPE);
	assert(error_of("{\"flags\":{\"maybe\":\"x\"}}", 0) == PROTOBUF_C_JSON_ERROR_TYPE);
	assert(error_of("{\"color\":\"BLUE\"}", 0) == PROTOBUF_C_JSON_ERROR_UNKNOWN_ENUM);
	assert(error_of("{\"data\":\"@@\"}", 0) == PROTOBUF_C_JSON_ERROR_BASE64);
	assert(error_of("{\"data\":\"A\"}", 0) == PROTOBUF_C_JSON_ERROR_BASE64);
	assert(error_of("{\"data\":\"AB==\"}", 0) == PROTOBUF_C_JSON_ERROR_BASE64);
	assert(error_of("{\"str\":\"\\ud800\"}", 0) == PROTOBUF_C_JSON_ERROR_UTF8);
	assert(error_of("{\"str\":\"\\udc00\"}", 0) == PROTOBUF_C_JSON_ERROR_UTF8);
	assert(error_of("{\"str\":\"a\\u0000b\"}", 0) == PROTOBUF_C_JSON_ERROR_UTF8);
	assert(error_of("{\"str\":\"\xff\"}", 0) == PROTOBUF_C_JSON_ERROR_UTF8);
	assert(error_of("{\"str\":\"\xc0\x80\"}", 0) == PROTOBUF_C_JSON_ERROR_UTF8);
	assert(error_of("{\"text\":\"a\",\"big\":1}", 0) == PROTOBUF_C_JSON_ERROR_ONEOF);
	assert(error_of("{\"i32\":1,}", 0) == PROTOBUF_C_JSON_ERROR_SYNTAX);
	assert(error_of("{\"i32\" 1}", 0) == PROTOBUF_C_JSON_ERROR_SYNTAX);
	assert(error_of("{\"i32\":01}", 0) == PROTOBUF_C_JSON_ERROR_SYNTAX);
	assert(error_of("{\"i32\":+1}", 0) == PROTOBUF_C_JSON_ERROR_TYPE);
	assert(error_of("{i32:1}", 0) == PROTOBUF_C_JSON_ERROR_SYNTAX);
	assert(error_of("{\"str\":\"a\tb\"}", 0) == PROTOBUF_C_JSON_ERROR_SYNTAX);
	assert(error_of("{\"str\":\"\\x\"}", 0) == PROTOBUF_C_JSON_ERROR_SYNTAX);
	assert(error_of("[{}]", 0) == PROTOBUF_C_JSON_ERROR_SYNTAX);
	assert(error_of("{} x", 0) == PROTOBUF_C_JSON_ERROR_SYNTAX);
	assert(error_of("{\"ints\":[1}", 0) == PROTOBUF_C_JSON_ERROR_SYNTAX);
	assert(error_of("{\"i32\":1}}", 0) == PROTOBUF_C_JSON_ERROR_SYNTAX);
	/* well-known types are not read, yet */
	{
		ProtobufCMessageDescriptor fake = json_test__inner__descriptor;

		fake.name = "google.protobuf.Timestamp";
		assert(!READ_CH(&fake, 0, 0, &c, &err, "{}"));
		assert(err.code == PROTOBUF_C_JSON_ERROR_UNSUPPORTED);
	}

	/* the input ends inside a value */
	assert(!READ_CH(ALL_DESC, 0, 0, &c, &err, "{\"inner\":{\"name\":\"a\"}"));
	assert(err.code == PROTOBUF_C_JSON_ERROR_INCOMPLETE);
	assert(!READ_CH(ALL_DESC, 0, 3, &c, &err, "{\"str\":\"ab"));
	assert(err.code == PROTOBUF_C_JSON_ERROR_INCOMPLETE);
	collect_clear(&c);
}

static void
test_limits_and_abort(void)
{
	ProtobufCJsonReaderOptions o = PROTOBUF_C_JSON_READER_OPTIONS_INIT;
	ProtobufCJsonReader *r;
	Collect c;
	const char *deep = "{\"zzz\":[[[[[[1]]]]]]}";
	const char *two = "{\"i32\":1}{\"i32\":2}{\"i32\":3}";

	memset(&c, 0, sizeof c);
	o.descriptor = ALL_DESC;
	o.on_message = collect_cb;
	o.user_data = &c;
	o.flags = PROTOBUF_C_JSON_READER_IGNORE_UNKNOWN_FIELDS;
	o.max_depth = 4;
	r = protobuf_c_json_reader_new(&o);
	assert(!protobuf_c_json_reader_feed(r, deep, strlen(deep)));
	assert(protobuf_c_json_reader_error(r)->code == PROTOBUF_C_JSON_ERROR_TOO_DEEP);
	/* a failed reader stays failed */
	assert(!protobuf_c_json_reader_feed(r, "{}", 2));
	assert(!protobuf_c_json_reader_finish(r));
	protobuf_c_json_reader_free(r);

	o.max_depth = 0;
	o.max_value_size = 20;
	r = protobuf_c_json_reader_new(&o);
	assert(protobuf_c_json_reader_feed(r, "{\"i32\":1}", 9));	/* 9 bytes */
	assert(!protobuf_c_json_reader_feed(r, "{\"str\":\"0123456789abcdef\"}", 26));
	assert(protobuf_c_json_reader_error(r)->code == PROTOBUF_C_JSON_ERROR_TOO_LARGE);
	protobuf_c_json_reader_free(r);
	/* the same split into pieces */
	r = protobuf_c_json_reader_new(&o);
	assert(protobuf_c_json_reader_feed(r, "{\"str\":\"0123", 12));
	assert(!protobuf_c_json_reader_feed(r, "456789abcdef\"}", 14));
	assert(protobuf_c_json_reader_error(r)->code == PROTOBUF_C_JSON_ERROR_TOO_LARGE);
	protobuf_c_json_reader_free(r);
	collect_clear(&c);

	/* the callback says stop */
	c.stop_after = 2;
	o.max_value_size = 0;
	o.flags = 0;
	r = protobuf_c_json_reader_new(&o);
	assert(!protobuf_c_json_reader_feed(r, two, strlen(two)));
	assert(protobuf_c_json_reader_error(r)->code == PROTOBUF_C_JSON_ERROR_ABORTED);
	assert(c.n == 2);
	protobuf_c_json_reader_free(r);
	collect_clear(&c);

	/* bad options, and freeing nothing */
	o.on_message = NULL;
	assert(protobuf_c_json_reader_new(&o) == NULL);
	assert(protobuf_c_json_reader_new(NULL) == NULL);
	protobuf_c_json_reader_free(NULL);

	/* unknown things can be ignored: unknown fields (which must still be
	 * JSON), and enum values */
	{
		Collect k;
		ProtobufCJsonError err;
		JsonTest__All *m;

		memset(&k, 0, sizeof k);
		assert(READ_CH(ALL_DESC, PROTOBUF_C_JSON_READER_IGNORE_UNKNOWN_FIELDS, 0, &k, NULL, "{\"zzz\":{\"a\":[1,2,{\"b\":null,\"c\":\"}\"}]},\"i32\":3}"));
		assert(((JsonTest__All *) k.msgs[0])->i32 == 3);
		collect_clear(&k);
		assert(!READ_CH(ALL_DESC, PROTOBUF_C_JSON_READER_IGNORE_UNKNOWN_FIELDS, 0, &k, &err, "{\"zzz\":[1,,2]}"));
		assert(err.code == PROTOBUF_C_JSON_ERROR_SYNTAX);
		assert(READ_CH(ALL_DESC, PROTOBUF_C_JSON_READER_IGNORE_UNKNOWN_ENUM_VALUES, 0, &k, NULL, "{\"color\":\"BLUE\",\"colors\":[\"RED\",\"BLUE\"]}"));
		m = (JsonTest__All *) k.msgs[0];
		assert(m->color == 0 && m->n_colors == 1);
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
	assert(m->a == 1 && m->has_mode && m->mode == JSON_TEST2__MODE__ON);
	assert(m->text != NULL && strcmp(m->text, "t") == 0);
	assert(m->n_modes == 2 && m->modes[1] == JSON_TEST2__MODE__OFF);
	collect_clear(&c);

	/* presence is not invented */
	assert(READ_CH(d, 0, 0, &c, NULL, "{\"a\":2}"));
	m = (JsonTest2__Req *) c.msgs[0];
	assert(!m->has_mode && m->text == NULL);
	collect_clear(&c);

	assert(!READ_CH(d, 0, 0, &c, &err, "{\"mode\":\"ON\"}"));
	assert(err.code == PROTOBUF_C_JSON_ERROR_REQUIRED);
	assert(strstr(err.message, "a") != NULL);
	assert(!READ_CH(d, 0, 0, &c, &err, "{\"a\":null}"));
	assert(err.code == PROTOBUF_C_JSON_ERROR_REQUIRED);

	/* a closed enum does not take numbers it does not have */
	assert(!READ_CH(d, 0, 0, &c, &err, "{\"a\":1,\"mode\":5}"));
	assert(err.code == PROTOBUF_C_JSON_ERROR_UNKNOWN_ENUM);
	assert(READ_CH(d, PROTOBUF_C_JSON_READER_IGNORE_UNKNOWN_ENUM_VALUES, 0, &c, NULL, "{\"a\":1,\"mode\":5}"));
	assert(!((JsonTest2__Req *) c.msgs[0])->has_mode);
	collect_clear(&c);
	/* the open enum of the proto3 file does */
	assert(READ_CH(ALL_DESC, 0, 0, &c, NULL, "{\"color\":77}"));
	assert(((JsonTest__All *) c.msgs[0])->color == 77);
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
	memset(h + 1, 0xA5, size);	/* garbage: the reader must not rely on zero */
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

	assert(strcmp(sec->user, "alice") == 0);
	assert(strcmp(sec->password, "hunter2hunter2") == 0);
	assert(sec->key.len == 13 && memcmp(sec->key.data, "secretkey1234", 13) == 0);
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
	ProtobufCJsonReaderOptions o = PROTOBUF_C_JSON_READER_OPTIONS_INIT;
	ProtobufCJsonReader *r;
	Spy spy = { 0 };
	size_t i, len = sizeof text - 1;
	int wiped;
	unsigned char zero[64] = { 0 };

	o.descriptor = &json_test__secret__descriptor;
	o.on_message = spy_cb;
	o.user_data = &spy;
	o.flags = flags;
	o.allocator = &a;
	r = protobuf_c_json_reader_new(&o);
	assert(r != NULL);
	for (i = 0; i < len; i += chunk)
		assert(protobuf_c_json_reader_feed(r, text + i,
						   len - i < chunk ? len - i : chunk));
	assert(protobuf_c_json_reader_finish(r));
	assert(spy.seen == 1);
	/* The reader still owns that memory (it is kept for the next message):
	 * has it been cleared? */
	wiped = memcmp(spy.password, zero, 14) == 0 && memcmp(spy.key, zero, 13) == 0 &&
		memcmp(spy.msg, zero, sizeof *spy.msg) == 0;
	protobuf_c_json_reader_free(r);
	assert(k->live == 0);
	return wiped;
}

static void
test_secure(void)
{
	Checker k;

	/* without the flag the memory keeps what it held... */
	memset(&k, 0, sizeof k);
	assert(!run_secure(0, 1000, &k));
	assert(k.freed_nonzero > 0);
	memset(&k, 0, sizeof k);
	assert(!run_secure(0, 1, &k));
	assert(k.freed_nonzero > 0);

	/* ...and with it, nothing is given back that is not zero, and what the
	 * callback saw is zero by the time the feed call returns, whether the
	 * text was parsed in place or collected */
	memset(&k, 0, sizeof k);
	assert(run_secure(PROTOBUF_C_JSON_READER_SECURE, 1000, &k));
	assert(k.freed_blocks > 0 && k.freed_nonzero == 0);
	memset(&k, 0, sizeof k);
	assert(run_secure(PROTOBUF_C_JSON_READER_SECURE, 1, &k));
	assert(k.freed_blocks > 0 && k.freed_nonzero == 0);
	memset(&k, 0, sizeof k);
	assert(run_secure(PROTOBUF_C_JSON_READER_SECURE, 5, &k));
	assert(k.freed_nonzero == 0);

	/* a failed read, and blocks beyond the first, are wiped too */
	{
		ProtobufCAllocator a = { chk_alloc, chk_free, &k };
		ProtobufCJsonReaderOptions o = PROTOBUF_C_JSON_READER_OPTIONS_INIT;
		ProtobufCJsonReader *r;
		char *big = malloc(60000);
		size_t n = 0;
		int i;
		Collect c;

		memset(&k, 0, sizeof k);
		memset(&c, 0, sizeof c);
		o.descriptor = ALL_DESC;
		o.on_message = collect_cb;
		o.user_data = &c;
		o.flags = PROTOBUF_C_JSON_READER_SECURE;
		o.allocator = &a;
		r = protobuf_c_json_reader_new(&o);
		n += (size_t) sprintf(big + n, "{\"strs\":[");
		for (i = 0; i < 3000; i++)
			n += (size_t) sprintf(big + n, "%s\"password-%d\"", i ? "," : "", i);
		n += (size_t) sprintf(big + n, "],\"i32\":\"oops\"}");
		assert(!protobuf_c_json_reader_feed(r, big, n / 2) ||
		       !protobuf_c_json_reader_feed(r, big + n / 2, n - n / 2));
		protobuf_c_json_reader_free(r);
		assert(k.live == 0 && k.freed_nonzero == 0);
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
	ProtobufCJsonWriteOptions o = PROTOBUF_C_JSON_WRITE_OPTIONS_INIT;
	char *rv = NULL;

	o.flags = flags;
	if (protobuf_c_json_write(m, (ProtobufCBuffer *) &out, &o)) {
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
			assert(0); \
		} \
		free(got_); \
	} while (0)

static void
test_write_basics(void)
{
	JsonTest__All all = JSON_TEST__ALL__INIT;
	JsonTest__Inner inner = JSON_TEST__INNER__INIT;
	JsonTest__Secret sec = JSON_TEST__SECRET__INIT;

	EXPECT_JSON(&all, 0, "{}");
	EXPECT_JSON(&all, PROTOBUF_C_JSON_WRITE_PRETTY, "{}");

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
	EXPECT_JSON(&all, PROTOBUF_C_JSON_WRITE_ENUMS_AS_NUMBERS,
		"{\"i32\":-5,\"i64\":\"-9223372036854775808\",\"u32\":4000000000,"
		"\"u64\":\"18446744073709551615\",\"flag\":true,"
		"\"str\":\"a\\\"b\\\\c\\n\\t\\u0001\xc3\xa9\",\"color\":2}");
	all.color = (JsonTest__Color) 77;		/* no name: the number */
	all.str = NULL;
	all.u32 = all.u64 = 0;
	all.i64 = 0;
	EXPECT_JSON(&all, PROTOBUF_C_JSON_WRITE_NEWLINE,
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
	EXPECT_JSON(&all, PROTOBUF_C_JSON_WRITE_PRETTY,
		"{\n  \"data\": \"/+8AAQ==\",\n  \"inner\": {\n    \"name\": \"in\"\n  }\n}");

	/* names */
	memset(&all, 0, sizeof all);
	all.base.descriptor = ALL_DESC;
	all.snake_case_name = "s";
	all.renamed = "r";
	EXPECT_JSON(&all, 0, "{\"snakeCaseName\":\"s\",\"customName\":\"r\"}");
	EXPECT_JSON(&all, PROTOBUF_C_JSON_WRITE_PROTO_NAMES,
		"{\"snake_case_name\":\"s\",\"renamed\":\"r\"}");

	/* defaults */
	memset(&sec, 0, sizeof sec);
	sec.base.descriptor = &json_test__secret__descriptor;
	EXPECT_JSON(&sec, 0, "{}");
	EXPECT_JSON(&sec, PROTOBUF_C_JSON_WRITE_EMIT_DEFAULTS,
		"{\"user\":\"\",\"password\":\"\",\"key\":\"\"}");
	{
		JsonTest__All e = JSON_TEST__ALL__INIT;

		EXPECT_JSON(&e, PROTOBUF_C_JSON_WRITE_EMIT_DEFAULTS | PROTOBUF_C_JSON_WRITE_PROTO_NAMES,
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
test_write_containers(void)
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
	EXPECT_JSON(&all, PROTOBUF_C_JSON_WRITE_PRETTY,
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

		assert(strstr(s, "\"text\":\"t\"") != NULL && strstr(s, "big") == NULL);
		free(s);
	}
}

static void
test_write_proto2_and_errors(void)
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
	assert(!protobuf_c_json_write(&all.base, (ProtobufCBuffer *) &out, NULL));
	PROTOBUF_C_BUFFER_SIMPLE_CLEAR(&out);
	{
		ProtobufCMessageDescriptor fake = json_test__inner__descriptor;
		JsonTest__Inner in = JSON_TEST__INNER__INIT;

		fake.name = "google.protobuf.Timestamp";
		in.base.descriptor = &fake;
		assert(write_json(&in.base, 0) == NULL);
	}
}

/* Whatever we write, we can read back, whichever way it is written. */
static void
test_write_roundtrip(void)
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
		PROTOBUF_C_JSON_WRITE_PRETTY,
		PROTOBUF_C_JSON_WRITE_PROTO_NAMES,
		PROTOBUF_C_JSON_WRITE_PRETTY | PROTOBUF_C_JSON_WRITE_EMIT_DEFAULTS,
		PROTOBUF_C_JSON_WRITE_ENUMS_AS_NUMBERS | PROTOBUF_C_JSON_WRITE_NEWLINE
	};
	Collect c;
	size_t k;

	memset(&c, 0, sizeof c);
	assert(read_text(ALL_DESC, 0, text, sizeof text - 1, 0, &c, NULL));
	for (k = 0; k < sizeof modes / sizeof modes[0]; k++) {
		char *written = write_json(c.msgs[0], modes[k]);
		Collect back;
		uint8_t *a, *b;
		size_t la, lb;
		char *again;

		assert(written != NULL);
		memset(&back, 0, sizeof back);
		assert(read_text(ALL_DESC, 0, written, strlen(written), 3, &back, NULL));
		assert(back.n == 1);
		la = protobuf_c_message_get_packed_size(c.msgs[0]);
		lb = protobuf_c_message_get_packed_size(back.msgs[0]);
		a = malloc(la + 1);
		b = malloc(lb + 1);
		protobuf_c_message_pack(c.msgs[0], a);
		protobuf_c_message_pack(back.msgs[0], b);
		assert(la == lb && memcmp(a, b, la) == 0);
		/* and writing the copy gives the same text */
		again = write_json(back.msgs[0], modes[k]);
		assert(strcmp(again, written) == 0);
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
		ProtobufCJsonWriteOptions wo = PROTOBUF_C_JSON_WRITE_OPTIONS_INIT;

		a.name = "one"; a.value = 1;
		b.name = "two"; b.value = 2;
		wo.flags = PROTOBUF_C_JSON_WRITE_NEWLINE;
		assert(protobuf_c_json_write(&a.base, (ProtobufCBuffer *) &out, &wo));
		assert(protobuf_c_json_write(&b.base, (ProtobufCBuffer *) &out, &wo));
		assert(read_text(&json_test__inner__descriptor, 0, (char *) out.data,
				 out.len, 0, &c, NULL));
		assert(c.n == 2 && strcmp(((JsonTest__Inner *) c.msgs[1])->name, "two") == 0);
		collect_clear(&c);
		PROTOBUF_C_BUFFER_SIMPLE_CLEAR(&out);
	}
}

/* the writer gathers 512 bytes at a time, and escapes control characters */
static void
test_write_long_and_control(void)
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
		assert(got != NULL && strcmp(got, want) == 0);
		free(got);
	}
}

static void
test_write_map_keys(void)
{
	static const char json[] =
		"{\"i32\":{\"-2147483648\":1},\"s32\":{\"-1\":2},\"sf32\":{\"2147483647\":3},"
		"\"u32\":{\"4294967295\":4},\"f32\":{\"0\":5},"
		"\"i64\":{\"-9223372036854775808\":6},\"s64\":{\"-5000000000\":7},"
		"\"sf64\":{\"9223372036854775807\":8},"
		"\"u64\":{\"18446744073709551615\":9},\"f64\":{\"5000000000\":10}}";
	Collect c;

	memset(&c, 0, sizeof c);
	assert(read_text(&json_test__keys__descriptor, 0, json, sizeof json - 1, 0, &c, NULL));
	EXPECT_JSON(c.msgs[0], 0, json);
	EXPECT_JSON(c.msgs[0], PROTOBUF_C_JSON_WRITE_SECURE, json);
	collect_clear(&c);
}

/* optimize_for = CODE_SIZE leaves out the names that JSON is made of */
static void
test_write_without_names(void)
{
	Foo__TestMessLite lite = FOO__TEST_MESS_LITE__INIT;

	assert(lite.base.descriptor->n_fields > 0 &&
	       lite.base.descriptor->fields[0].name == NULL);
	assert(write_json(&lite.base, 0) == NULL);
}

static void
test_write_secure(void)
{
	Checker k;
	ProtobufCAllocator a = { chk_alloc, chk_free, &k };
	ProtobufCSecureBuffer sb;
	ProtobufCJsonWriteOptions o = PROTOBUF_C_JSON_WRITE_OPTIONS_INIT;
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
	assert(plain != NULL);

	/* the flag changes nothing about the output */
	{
		char *sec = write_json(&all.base, PROTOBUF_C_JSON_WRITE_SECURE);

		assert(sec != NULL && strcmp(sec, plain) == 0);
		free(sec);
	}

	/* a buffer that grows several times gives back only zeroes */
	memset(&k, 0, sizeof k);
	protobuf_c_secure_buffer_init(&sb, &a);
	o.flags = PROTOBUF_C_JSON_WRITE_SECURE;
	assert(protobuf_c_json_write(&all.base, &sb.base, &o));
	assert(!sb.failed && sb.len == strlen(plain) && memcmp(sb.data, plain, sb.len) == 0);
	assert(k.live == 1 && k.freed_blocks >= 2 && k.freed_nonzero == 0);
	protobuf_c_secure_buffer_clear(&sb);
	assert(k.live == 0 && k.freed_nonzero == 0 && sb.data == NULL && sb.len == 0);
	/* and can be used again, with the system allocator too */
	protobuf_c_secure_buffer_init(&sb, NULL);
	assert(protobuf_c_json_write(&all.base, &sb.base, &o));
	assert(sb.len == strlen(plain));
	protobuf_c_secure_buffer_clear(&sb);
	free(plain);
}

int
main(void)
{
	test_scalars();
	test_repeated_maps_oneof();
	test_stream_of_values();
	test_errors();
	test_limits_and_abort();
	test_proto2();
	test_secure();
	test_write_basics();
	test_write_containers();
	test_write_proto2_and_errors();
	test_write_roundtrip();
	test_write_secure();
	test_write_long_and_control();
	test_write_map_keys();
	test_write_without_names();
	puts("json: ok");
	return 0;
}
