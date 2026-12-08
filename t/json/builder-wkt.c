/*
 * The builder with the well-known types: Timestamp, Duration, FieldMask,
 * the wrappers, Struct, Value and ListValue, with pads so small that they
 * move all the time.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "protobuf-c/protobuf-c-json-builder.h"
#include "t/json/json-wkt.pb-c.h"
#include "t/test-assert.h"

/* does the text have a backslash: what the lexer tells the builder */
static bool
has_bs(const char *p, size_t n)
{
	return memchr(p, '\\', n) != NULL;
}

#define OK(x) test_assert((x) == BUILDER_OK)

static void name(Builder *b, const char *s) { OK(builder_append_field_name(b, s, strlen(s), 1, 1, has_bs(s, strlen(s)))); }
static void num(Builder *b, const char *s) { OK(builder_append_number(b, s, strlen(s), 1, 1)); }
static void str(Builder *b, const char *s) { OK(builder_append_string(b, s, strlen(s), 1, 1, has_bs(s, strlen(s)))); }
static void obj(Builder *b) { OK(builder_begin_object(b)); }
static void end(Builder *b) { OK(builder_end_object(b)); }
static void arr(Builder *b) { OK(builder_begin_array(b)); }
static void endarr(Builder *b) { OK(builder_end_array(b)); }

static void
build(Builder *b)
{
	int i;

	obj(b);
	name(b, "ts"); str(b, "1970-01-01T00:00:01.5+01:00");
	name(b, "dur"); str(b, "-3.5s");
	name(b, "mask"); str(b, "userName,address.city");
	name(b, "i32"); num(b, "5");
	name(b, "u32"); str(b, "7");
	name(b, "i64"); str(b, "9007199254740993");
	name(b, "flt"); num(b, "1.5");
	name(b, "dbl"); OK(builder_append_number(b, "2.", 2, 1, 0));
	OK(builder_append_number(b, "5", 1, 0, 0));
	OK(builder_append_number(b, "e0", 2, 0, 1));
	name(b, "flag"); OK(builder_set_bool(b, true));
	name(b, "str"); OK(builder_append_string(b, "h", 1, 1, 0, has_bs("h", 1))); OK(builder_append_string(b, "i\\n", 3, 0, 1, has_bs("i\\n", 3)));
	name(b, "data"); str(b, "AQI=");
	name(b, "u64"); OK(builder_set_null(b));		/* unset */

	name(b, "st");
	obj(b);
	name(b, "a"); num(b, "1");
	name(b, "b");
	arr(b);
	OK(builder_set_bool(b, true));
	OK(builder_set_null(b));
	str(b, "x");
	obj(b);
	name(b, "c"); obj(b); end(b);
	end(b);
	endarr(b);
	end(b);

	name(b, "val"); str(b, "just a string");
	name(b, "list");
	arr(b);
	num(b, "1");
	arr(b); num(b, "2"); endarr(b);
	endarr(b);

	name(b, "tss");
	arr(b);
	for (i = 0; i < 40; i++) {
		char t[40];

		snprintf(t, sizeof t, "2000-01-01T00:00:%02dZ", i % 60);
		str(b, t);
	}
	endarr(b);
	name(b, "vals");
	arr(b);
	num(b, "1");
	OK(builder_set_null(b));
	obj(b); name(b, "k"); arr(b); endarr(b); end(b);
	endarr(b);
	name(b, "durs");
	obj(b);
	name(b, "a"); str(b, "1s");
	name(b, "b"); str(b, "2.000000001s");
	end(b);
	name(b, "nothing"); OK(builder_set_null(b));
	name(b, "eitherVal"); OK(builder_set_null(b));
	end(b);
	test_assert(builder_done(b));
}

static void
check(const JsonWkt__W *w)
{
	size_t i;

	test_assert(w->ts && w->ts->seconds == 1 - 3600 && w->ts->nanos == 500000000);
	test_assert(w->dur && w->dur->seconds == -3 && w->dur->nanos == -500000000);
	test_assert(w->mask && w->mask->n_paths == 2);
	test_assert(strcmp(w->mask->paths[0], "user_name") == 0);
	test_assert(strcmp(w->mask->paths[1], "address.city") == 0);
	test_assert(w->i32 && w->i32->value == 5);
	test_assert(w->u32 && w->u32->value == 7);
	test_assert(w->i64 && w->i64->value == 9007199254740993LL);
	test_assert(w->flt && w->flt->value == 1.5f);
	test_assert(w->dbl && w->dbl->value == 2.5);
	test_assert(w->flag && w->flag->value);
	test_assert(w->str && strcmp(w->str->value, "hi\n") == 0);
	test_assert(w->data && w->data->value.len == 2 && w->data->value.data[1] == 2);
	test_assert(w->u64 == NULL);

	test_assert(w->st && w->st->n_fields == 2);
	test_assert(strcmp(w->st->fields[0]->key, "a") == 0);
	test_assert(w->st->fields[0]->value->kind_case == GOOGLE__PROTOBUF__VALUE__KIND_NUMBER_VALUE);
	test_assert(w->st->fields[0]->value->number_value == 1);
	{
		const Google__Protobuf__Value *bv = w->st->fields[1]->value;
		const Google__Protobuf__ListValue *l;

		test_assert(strcmp(w->st->fields[1]->key, "b") == 0);
		test_assert(bv->kind_case == GOOGLE__PROTOBUF__VALUE__KIND_LIST_VALUE);
		l = bv->list_value;
		test_assert(l->n_values == 4);
		test_assert(l->values[0]->kind_case == GOOGLE__PROTOBUF__VALUE__KIND_BOOL_VALUE && l->values[0]->bool_value);
		test_assert(l->values[1]->kind_case == GOOGLE__PROTOBUF__VALUE__KIND_NULL_VALUE);
		test_assert(l->values[2]->kind_case == GOOGLE__PROTOBUF__VALUE__KIND_STRING_VALUE);
		test_assert(strcmp(l->values[2]->string_value, "x") == 0);
		test_assert(l->values[3]->kind_case == GOOGLE__PROTOBUF__VALUE__KIND_STRUCT_VALUE);
		test_assert(l->values[3]->struct_value->n_fields == 1);
		test_assert(strcmp(l->values[3]->struct_value->fields[0]->key, "c") == 0);
		test_assert(l->values[3]->struct_value->fields[0]->value->struct_value->n_fields == 0);
	}
	test_assert(w->val && w->val->kind_case == GOOGLE__PROTOBUF__VALUE__KIND_STRING_VALUE);
	test_assert(strcmp(w->val->string_value, "just a string") == 0);
	test_assert(w->list && w->list->n_values == 2);
	test_assert(w->list->values[0]->number_value == 1);
	test_assert(w->list->values[1]->list_value->n_values == 1);
	test_assert(w->list->values[1]->list_value->values[0]->number_value == 2);

	test_assert(w->n_tss == 40);
	for (i = 0; i < 40; i++)
		test_assert(w->tss[i]->seconds == 946684800 + (int64_t) i);
	test_assert(w->n_vals == 3);
	test_assert(w->vals[0]->number_value == 1);
	test_assert(w->vals[1]->kind_case == GOOGLE__PROTOBUF__VALUE__KIND_NULL_VALUE);
	test_assert(w->vals[2]->struct_value->fields[0]->value->list_value->n_values == 0);
	test_assert(w->n_durs == 2);
	test_assert(strcmp(w->durs[0]->key, "a") == 0 && w->durs[0]->value->seconds == 1);
	test_assert(w->durs[1]->value->seconds == 2 && w->durs[1]->value->nanos == 1);
	test_assert(w->either_case == JSON_WKT__W__EITHER_EITHER_VAL);
	test_assert(w->either_val->kind_case == GOOGLE__PROTOBUF__VALUE__KIND_NULL_VALUE);
}

static void
test_errors(void)
{
	BuilderOptions o = { 0 };
	Builder *b;

	o.min_pad_size = 8;
#define FRESH() do { b = builder_new(&json_wkt__w__descriptor, &o); obj(b); } while (0)
	FRESH(); name(b, "ts");
	test_assert(builder_append_string(b, "yesterday", 9, 1, 1, has_bs("yesterday", 9)) == BUILDER_ERROR);
	builder_free(b);
	FRESH(); name(b, "ts");
	test_assert(builder_append_string(b, "2026-02-30T00:00:00Z", 20, 1, 1, has_bs("2026-02-30T00:00:00Z", 20)) == BUILDER_ERROR);
	test_assert(builder_error(b)->code == PROTOBUF_C_JSON_ERROR_RANGE);
	builder_free(b);
	FRESH(); name(b, "ts");
	test_assert(builder_begin_object(b) == BUILDER_ERROR);	/* not an object */
	builder_free(b);
	FRESH(); name(b, "dur");
	test_assert(builder_append_string(b, "3.5", 3, 1, 1, has_bs("3.5", 3)) == BUILDER_ERROR);	/* no s */
	builder_free(b);
	FRESH(); name(b, "i32");
	test_assert(builder_begin_object(b) == BUILDER_ERROR);	/* a bare value */
	builder_free(b);
	FRESH(); name(b, "i32");
	test_assert(builder_append_number(b, "2147483648", 10, 1, 1) == BUILDER_ERROR);
	test_assert(builder_error(b)->code == PROTOBUF_C_JSON_ERROR_RANGE);
	builder_free(b);
	FRESH(); name(b, "mask");
	test_assert(builder_append_string(b, "user_name", 9, 1, 1, has_bs("user_name", 9)) == BUILDER_ERROR);
	builder_free(b);
}

static const ProtobufCMessageDescriptor *const known[] = {
	&json_wkt__payload__descriptor, &json_wkt__w__descriptor,
	&google__protobuf__timestamp__descriptor, &google__protobuf__struct__descriptor,
	&google__protobuf__any__descriptor
};
static const ProtobufCJsonDescriptorList known_list = { 5, known };

static Builder *
any_builder(size_t min_pad)
{
	BuilderOptions o = { 0 };
	Builder *b;

	o.min_pad_size = min_pad;
	o.resolve = protobuf_c_json_resolve_in_list;
	o.resolve_data = (void *) &known_list;
	b = builder_new(&json_wkt__w__descriptor, &o);
	test_assert(b != NULL);
	return b;
}

#define TYPE_URL "type.googleapis.com/"

static void
build_any(Builder *b)
{
	obj(b);
	name(b, "any");
	obj(b);
	name(b, "@type"); str(b, TYPE_URL "json_wkt.W");
	name(b, "ts"); str(b, "1970-01-01T00:00:10Z");
	name(b, "any");
	obj(b);			/* an Any in the content of an Any */
	name(b, "@type"); OK(builder_append_string(b, TYPE_URL "json_wkt.Pay", 12 + 20, 1, 0, has_bs(TYPE_URL "json_wkt.Pay", 12 + 20)));
	OK(builder_append_string(b, "load", 4, 0, 1, has_bs("load", 4)));
	name(b, "name"); str(b, "inner");
	name(b, "n"); num(b, "42");
	end(b);
	name(b, "tss");
	arr(b); str(b, "1970-01-01T00:00:20Z"); str(b, "1970-01-01T00:00:30Z"); endarr(b);
	end(b);
	end(b);
	test_assert(builder_done(b));
}

static void
check_any(const JsonWkt__W *w)
{
	JsonWkt__W *inner;
	Google__Protobuf__Any *a;
	JsonWkt__Payload *p;

	test_assert(w->any != NULL);
	test_assert(strcmp(w->any->type_url, TYPE_URL "json_wkt.W") == 0);
	inner = json_wkt__w__unpack(NULL, w->any->value.len, w->any->value.data);
	test_assert(inner != NULL);
	test_assert(inner->ts->seconds == 10);
	test_assert(inner->n_tss == 2 && inner->tss[1]->seconds == 30);
	a = inner->any;
	test_assert(a != NULL && strcmp(a->type_url, TYPE_URL "json_wkt.Payload") == 0);
	p = json_wkt__payload__unpack(NULL, a->value.len, a->value.data);
	test_assert(p != NULL && strcmp(p->name, "inner") == 0 && p->n == 42);
	json_wkt__payload__free_unpacked(p, NULL);
	json_wkt__w__free_unpacked(inner, NULL);
}

static void
test_any(void)
{
	static const size_t sizes[] = { 8, 64, 1 << 20 };
	size_t i;
	Builder *b;
	const JsonWkt__W *w;

	for (i = 0; i < 3; i++) {
		size_t moves;
		int round;

		b = any_builder(sizes[i]);
		for (round = 0; round < 3; round++) {
			build_any(b);
			check_any((const JsonWkt__W *) builder_root(b));
			builder_reset(b);
			if (round == 0)
				moves = builder_n_moves(b);
		}
		test_assert(builder_n_moves(b) == moves);	/* the children too */
		builder_free(b);
	}

	/* a type that is not an object: {"@type": Timestamp, "value": "..."}, and one that is
	 * a Struct, the empty Any, and an Any after other fields */
	b = any_builder(8);
	obj(b);
	name(b, "str"); OK(builder_set_null(b));
	name(b, "any");
	obj(b);
	name(b, "@type"); str(b, TYPE_URL "google.protobuf.Timestamp");
	name(b, "value"); str(b, "1970-01-01T00:01:00Z");
	end(b);
	end(b);
	w = (const JsonWkt__W *) builder_root(b);
	{
		Google__Protobuf__Timestamp *t = google__protobuf__timestamp__unpack(NULL, w->any->value.len, w->any->value.data);

		test_assert(t != NULL && t->seconds == 60);
		google__protobuf__timestamp__free_unpacked(t, NULL);
	}
	builder_reset(b);
	obj(b);
	name(b, "any");
	obj(b);
	name(b, "@type"); str(b, TYPE_URL "google.protobuf.Struct");
	name(b, "value");
	obj(b); name(b, "k"); arr(b); num(b, "1"); endarr(b); end(b);
	end(b);
	end(b);
	w = (const JsonWkt__W *) builder_root(b);
	{
		Google__Protobuf__Struct *st = google__protobuf__struct__unpack(NULL, w->any->value.len, w->any->value.data);

		test_assert(st != NULL && st->n_fields == 1 && strcmp(st->fields[0]->key, "k") == 0);
		test_assert(st->fields[0]->value->list_value->values[0]->number_value == 1);
		google__protobuf__struct__free_unpacked(st, NULL);
	}
	builder_reset(b);
	obj(b); name(b, "any"); obj(b); end(b); end(b);
	w = (const JsonWkt__W *) builder_root(b);
	test_assert(w->any != NULL && w->any->type_url[0] == 0 && w->any->value.len == 0);
	builder_free(b);

	/* errors */
	b = any_builder(8);
	obj(b); name(b, "any"); obj(b);
	test_assert(builder_append_field_name(b, "name", 4, 1, 1, has_bs("name", 4)) == BUILDER_ERROR);	/* @type first */
	builder_free(b);
	b = any_builder(8);
	obj(b); name(b, "any"); obj(b); name(b, "@type");
	test_assert(builder_append_string(b, TYPE_URL "no.Such", 27, 1, 1, has_bs(TYPE_URL "no.Such", 27)) == BUILDER_ERROR);
	test_assert(builder_error(b)->code == PROTOBUF_C_JSON_ERROR_UNSUPPORTED);
	builder_free(b);
	b = any_builder(8);
	obj(b); name(b, "any"); obj(b); name(b, "@type");
	test_assert(builder_append_string(b, "not a url", 9, 1, 1, has_bs("not a url", 9)) == BUILDER_ERROR);
	builder_free(b);
	b = any_builder(8);
	obj(b); name(b, "any"); obj(b);
	name(b, "@type"); str(b, TYPE_URL "google.protobuf.Timestamp");
	test_assert(builder_end_object(b) == BUILDER_ERROR);		/* no "value" */
	builder_free(b);
	b = any_builder(8);			/* an error inside the content is the error */
	obj(b); name(b, "any"); obj(b);
	name(b, "@type"); str(b, TYPE_URL "json_wkt.Payload");
	test_assert(builder_append_field_name(b, "nope", 4, 1, 1, has_bs("nope", 4)) == BUILDER_ERROR);
	test_assert(builder_error(b)->code == PROTOBUF_C_JSON_ERROR_UNKNOWN_FIELD);
	builder_free(b);
	{	/* two descriptors for Any */
		BuilderOptions o = { 0 };
		ProtobufCJsonError err;
		ProtobufCMessageDescriptor copy = google__protobuf__any__descriptor;
		ProtobufCFieldDescriptor fields[2];
		ProtobufCMessageDescriptor holder = json_wkt__w__descriptor;

		/* W has an Any; make a message that has W and a copy of the Any descriptor */
		memset(fields, 0, sizeof fields);
		fields[0].name = "w"; fields[0].id = 1; fields[0].label = PROTOBUF_C_LABEL_OPTIONAL;
		fields[0].type = PROTOBUF_C_TYPE_MESSAGE; fields[0].descriptor = &json_wkt__w__descriptor;
		fields[1].name = "a"; fields[1].id = 2; fields[1].label = PROTOBUF_C_LABEL_OPTIONAL;
		fields[1].type = PROTOBUF_C_TYPE_MESSAGE; fields[1].descriptor = &copy;
		holder.n_fields = 2;
		holder.fields = fields;
		holder.fields_sorted_by_name = NULL;
		o.error = &err;
		test_assert(builder_new(&holder, &o) == NULL);
		test_assert(err.code == PROTOBUF_C_JSON_ERROR_UNSUPPORTED);
	}
}

int
main(void)
{
	size_t sizes[] = { 8, 64, 1 << 20 }, i;

	for (i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
		BuilderOptions o = { 0 };
		Builder *b;
		size_t moves;
		int round;

		o.min_pad_size = sizes[i];
		b = builder_new(&json_wkt__w__descriptor, &o);
		for (round = 0; round < 3; round++) {
			build(b);
			check((const JsonWkt__W *) builder_root(b));
			builder_reset(b);
			if (round == 0)
				moves = builder_n_moves(b);
		}
		test_assert(builder_n_moves(b) == moves);	/* the second time, none */
		builder_free(b);
	}
	test_errors();
	test_any();
	printf("ok\n");
	return 0;
}
