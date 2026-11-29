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
	puts("json: ok");
	return 0;
}
