/*
 * Descriptors from FileDescriptorSets that protoc wrote (argv: the set of the
 * generated protos, of editions.proto, of group.proto; by default those that
 * make check makes in t/registry).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "google/protobuf/descriptor.pb-c.h"
#include <protobuf-c/protobuf-c-registry.h>

#include "t/registry/all-types.pb-c.h"
#include "t/registry/parse-proto2.pb-c.h"
#include "t/registry/svc.pb-c.h"
#include "t/test-assert.h"

static uint8_t *
read_all(const char *path, size_t *len)
{
	FILE *fp = fopen(path, "rb");
	uint8_t *data = malloc(1 << 20);

	test_assert(fp != NULL);
	*len = fread(data, 1, 1 << 20, fp);
	test_assert(*len > 0 && *len < (1 << 20));
	fclose(fp);
	return data;
}

static ProtobufCRegistry *
generated(void)
{
	ProtobufCRegistry *r = protobuf_c_registry_new(NULL);

	test_assert(protobuf_c_registry_add_service_deep(r, &svc__thing__svc_descriptor));
	test_assert(protobuf_c_registry_add_message_deep(r, &svc__stream__descriptor));
	test_assert(protobuf_c_registry_add_message_deep(r, &alltypes__all__descriptor));
	test_assert(protobuf_c_registry_add_message_deep(r, &alltypes__secret__descriptor));
	test_assert(protobuf_c_registry_add_message_deep(r, &pt2__shapes__descriptor));
	test_assert(protobuf_c_registry_add_message_deep(r, &pt2__defaults__descriptor));
	return r;
}

static void
show(const ProtobufCRegistryResult *res)
{
	if (res->code != PROTOBUF_C_REGISTRY_OK)
		fprintf(stderr, "error %d: %s\n", (int) res->code, res->message);
}

static void
test_against_generated(const uint8_t *data, size_t len)
{
	ProtobufCRegistry *gen = generated();
	ProtobufCRegistry *dyn = protobuf_c_registry_new(NULL);
	ProtobufCRegistryResult res;
	const ProtobufCSvcDescriptor *s;
	const ProtobufCMessageDescriptor *req;
	Svc__Req in = SVC__REQ__INIT, sub = SVC__REQ__INIT;
	Svc__Mood moods[2] = { SVC__MOOD__GLAD, SVC__MOOD__CALM };
	ProtobufCMessage *m;
	uint8_t a[256], b[256];
	size_t n;

	/* everything the set defines is what generated code says */
	protobuf_c_registry_add_file_descriptor_set_data(gen, len, data, &res);
	show(&res);
	test_assert(res.code == PROTOBUF_C_REGISTRY_OK);
	test_assert(res.n_services >= 1 && res.n_messages > 5);
	test_assert(protobuf_c_registry_find_service(gen, "svc.Thing") ==
		    &svc__thing__svc_descriptor);
	protobuf_c_registry_result_clear(&res);
	test_assert(protobuf_c_registry_find_message(gen, "svc.Req") ==
		    &svc__req__descriptor);

	/* on its own */
	protobuf_c_registry_add_file_descriptor_set_data(dyn, len, data, &res);
	show(&res);
	test_assert(res.code == PROTOBUF_C_REGISTRY_OK);
	protobuf_c_registry_result_clear(&res);
	/* and again: identical to itself */
	test_assert(protobuf_c_registry_add_file_descriptor_set_data(dyn, len, data, NULL));

	s = protobuf_c_registry_find_service(dyn, "svc.Thing");
	test_assert(s != NULL && s->service->n_methods == 4);
	test_assert(protobuf_c_svc_descriptor_method_flags(s, 0) == 0);
	test_assert(protobuf_c_svc_descriptor_method_flags(s, 1) == PROTOBUF_C_METHOD_OUTPUT_STREAMING);
	test_assert(protobuf_c_svc_descriptor_method_flags(s, 2) == PROTOBUF_C_METHOD_INPUT_STREAMING);
	test_assert(protobuf_c_svc_descriptor_method_flags(s, 3) == (PROTOBUF_C_METHOD_INPUT_STREAMING | PROTOBUF_C_METHOD_OUTPUT_STREAMING));
	test_assert(protobuf_c_service_descriptor_get_method_by_name(s->service, "Down") ==
		    &s->service->methods[1]);
	req = protobuf_c_registry_find_message(dyn, "svc.Req");
	test_assert(req != NULL && req != &svc__req__descriptor);
	test_assert(s->service->methods[0].input == req);

	/* the same bytes both ways */
	in.n = 7;
	in.name = "x";
	in.n_moods = 2;
	in.moods = moods;
	sub.n = 3;
	in.pick_case = SVC__REQ__PICK_SUB;
	in.sub = &sub;
	n = svc__req__pack(&in, a);
	m = protobuf_c_message_unpack(req, NULL, n, a);
	test_assert(m != NULL);
	test_assert(protobuf_c_message_pack(m, b) == n && memcmp(a, b, n) == 0);
	protobuf_c_message_free_unpacked(m, NULL);

	protobuf_c_registry_free(dyn);
	protobuf_c_registry_free(gen);
}

/* What the parser makes of svc.proto is what protoc says of it. */
static void
test_parser_services(const uint8_t *data, size_t len)
{
	ProtobufCRegistry *r = protobuf_c_registry_new(NULL);
	ProtobufCRegistryResult res;
	size_t tlen;
	uint8_t *text = read_all(SRCDIR "/t/registry/svc.proto", &tlen);

	test_assert(protobuf_c_registry_add_message_deep(r, &pt2__defaults__descriptor));
	protobuf_c_registry_parse_proto_string(r, tlen, (const char *) text, &res);
	show(&res);
	test_assert(res.code == PROTOBUF_C_REGISTRY_OK);
	test_assert(res.n_services == 1 && res.services[0]->service->n_methods == 4);
	protobuf_c_registry_result_clear(&res);
	protobuf_c_registry_add_file_descriptor_set_data(r, len, data, &res);
	show(&res);
	test_assert(res.code == PROTOBUF_C_REGISTRY_OK);
	protobuf_c_registry_result_clear(&res);
	protobuf_c_registry_free(r);
	free(text);
}

static void
test_conflict(const uint8_t *data, size_t len)
{
	ProtobufCRegistry *r = generated();
	Google__Protobuf__FileDescriptorSet *set =
		google__protobuf__file_descriptor_set__unpack(NULL, len, data);
	ProtobufCRegistryResult res;
	size_t i, j, changed = 0;

	test_assert(set != NULL);
	for (i = 0; i < set->n_file; i++)
		for (j = 0; j < set->file[i]->n_message_type; j++)
			if (strcmp(set->file[i]->message_type[j]->name, "Req") == 0) {
				set->file[i]->message_type[j]->field[0]->number = 100;
				changed++;
			}
	test_assert(changed == 1);
	test_assert(!protobuf_c_registry_add_file_descriptor_set(r, set, &res));
	test_assert(res.code == PROTOBUF_C_REGISTRY_ERROR_CONFLICT);
	test_assert(strstr(res.message, "svc.Req") != NULL);
	protobuf_c_registry_result_clear(&res);
	google__protobuf__file_descriptor_set__free_unpacked(set, NULL);
	protobuf_c_registry_free(r);
}

static const ProtobufCFieldDescriptor *
field(const ProtobufCMessageDescriptor *d, const char *name)
{
	const ProtobufCFieldDescriptor *f =
		protobuf_c_message_descriptor_get_field_by_name(d, name);

	test_assert(f != NULL);
	return f;
}

static void
test_editions(const uint8_t *data, size_t len)
{
	ProtobufCRegistry *r = protobuf_c_registry_new(NULL);
	ProtobufCRegistryResult res;
	const ProtobufCMessageDescriptor *m, *entry;
	const ProtobufCEnumDescriptor *closed;
	ProtobufCMessage *msg;
	static const uint8_t bad_checked[] = { 0x22, 1, 0xff, 0x18, 1 };
	static const uint8_t bad_unchecked[] = { 0x2a, 1, 0xff, 0x18, 1 };

	protobuf_c_registry_add_file_descriptor_set_data(r, len, data, &res);
	show(&res);
	test_assert(res.code == PROTOBUF_C_REGISTRY_OK);
	protobuf_c_registry_result_clear(&res);
	m = protobuf_c_registry_find_message(r, "ed.M");
	closed = protobuf_c_registry_find_enum(r, "ed.Closed");
	test_assert(m != NULL && closed != NULL);
	test_assert(closed->features->enum_type == PROTOBUF_C_ENUM_TYPE_CLOSED);
	test_assert(field(m, "implicit")->label == PROTOBUF_C_LABEL_NONE);
	test_assert(field(m, "explicit")->label == PROTOBUF_C_LABEL_OPTIONAL);
	test_assert(field(m, "required")->label == PROTOBUF_C_LABEL_REQUIRED);
	test_assert(field(m, "sub")->label == PROTOBUF_C_LABEL_OPTIONAL);
	test_assert(field(m, "in_oneof")->flags & PROTOBUF_C_FIELD_FLAG_ONEOF);
	test_assert(field(m, "packed")->flags & PROTOBUF_C_FIELD_FLAG_PACKED);
	test_assert(!(field(m, "expanded")->flags & PROTOBUF_C_FIELD_FLAG_PACKED));
	test_assert(*(const int *) field(m, "closed")->default_value == 6);
	test_assert(field(m, "loose")->flags & PROTOBUF_C_FIELD_FLAG_MAP);
	entry = field(m, "loose")->descriptor;
	test_assert(field(entry, "value")->features->utf8_validation ==
		    PROTOBUF_C_UTF8_VALIDATION_NONE);

	msg = protobuf_c_message_unpack(m, NULL, sizeof bad_checked, bad_checked);
	test_assert(msg == NULL);
	msg = protobuf_c_message_unpack(m, NULL, sizeof bad_unchecked, bad_unchecked);
	test_assert(msg != NULL);
	protobuf_c_message_free_unpacked(msg, NULL);
	protobuf_c_registry_free(r);
}

static void
test_group(const uint8_t *data, size_t len)
{
	ProtobufCRegistry *r = protobuf_c_registry_new(NULL);
	ProtobufCRegistryResult res;

	test_assert(!protobuf_c_registry_add_file_descriptor_set_data(r, len, data, &res));
	test_assert(res.code == PROTOBUF_C_REGISTRY_ERROR_UNSUPPORTED);
	test_assert(strstr(res.message, "group") != NULL);
	protobuf_c_registry_result_clear(&res);
	test_assert(protobuf_c_registry_find_message(r, "grp.M") == NULL);
	protobuf_c_registry_free(r);
}

/* A server may send anything: damaged sets must be refused, not crash. */
static void
test_damaged(const uint8_t *data, size_t len)
{
	uint8_t *copy = malloc(len);
	unsigned seed = 1, i, k, accepted = 0;

	for (i = 0; i < 20000; i++) {
		ProtobufCRegistry *r = protobuf_c_registry_new(NULL);

		memcpy(copy, data, len);
		for (k = 0; k <= i % 4; k++) {
			seed = seed * 1103515245u + 12345u;
			copy[(seed >> 8) % len] ^= (uint8_t) (1u << (seed % 8));
		}
		if (protobuf_c_registry_add_file_descriptor_set_data(r, len, copy, NULL))
			accepted++;
		protobuf_c_registry_free(r);
	}
	printf("damaged sets: %u of %u accepted\n", accepted, i);
	free(copy);
}

/* ---- describing: defaults, and json_name when a descriptor has none ---- */

static const Google__Protobuf__FieldDescriptorProto *
field_proto(const Google__Protobuf__FileDescriptorSet *set, const char *message,
	    const char *field)
{
	size_t i, j, k;

	for (i = 0; i < set->n_file; i++)
		for (j = 0; j < set->file[i]->n_message_type; j++) {
			const Google__Protobuf__DescriptorProto *m = set->file[i]->message_type[j];

			if (strcmp(m->name, message) != 0)
				continue;
			for (k = 0; k < m->n_field; k++)
				if (strcmp(m->field[k]->name, field) == 0)
					return m->field[k];
		}
	return NULL;
}

static const char *
default_text(const Google__Protobuf__FileDescriptorSet *set, const char *message,
	     const char *field)
{
	const Google__Protobuf__FieldDescriptorProto *f = field_proto(set, message, field);

	test_assert(f != NULL);
	return f->default_value != NULL ? f->default_value : "";
}

static void
test_describe_defaults(void)
{
	const ProtobufCMessageDescriptor *list[] = {
		&pt2__defaults__descriptor, &pt2__shapes__descriptor };
	ProtobufCDescriptorList l = { 0 };
	Google__Protobuf__FileDescriptorSet *set;
	ProtobufCMessageDescriptor copy;
	ProtobufCFieldDescriptor *fields;
	const ProtobufCMessageDescriptor *copy_list[1];
	float f_nan = (float) (0.0 / 0.0);
	double d_ninf = -1.0 / 0.0;
	size_t i;

	l.n_messages = 2;
	l.messages = list;
	set = protobuf_c_file_descriptor_set_new(&l, NULL);
	test_assert(set != NULL);
	test_assert(strcmp(default_text(set, "Defaults", "i32"), "-5") == 0);
	test_assert(strcmp(default_text(set, "Defaults", "i64"), "9007199254740993") == 0);
	test_assert(strcmp(default_text(set, "Defaults", "u32"), "16") == 0);
	test_assert(strcmp(default_text(set, "Defaults", "u64"), "18446744073709551615") == 0);
	test_assert(strcmp(default_text(set, "Defaults", "s32"), "-7") == 0);
	test_assert(strcmp(default_text(set, "Defaults", "s64"), "-9") == 0);
	test_assert(strcmp(default_text(set, "Defaults", "f32"), "3") == 0);
	test_assert(strcmp(default_text(set, "Defaults", "f64"), "4") == 0);
	test_assert(strcmp(default_text(set, "Defaults", "sf32"), "-1") == 0);
	test_assert(strcmp(default_text(set, "Defaults", "sf64"), "-2") == 0);
	test_assert(atof(default_text(set, "Defaults", "flt")) == 1.5);
	test_assert(atof(default_text(set, "Defaults", "dbl")) == -2250.0);
	test_assert(strcmp(default_text(set, "Defaults", "flag"), "true") == 0);
	test_assert(strcmp(default_text(set, "Defaults", "str"), "he said \"hi\"\n") == 0);
	test_assert(strcmp(default_text(set, "Defaults", "data"), "\\001\\002\\377") == 0);
	test_assert(strcmp(default_text(set, "Defaults", "level"), "HIGH") == 0);
	test_assert(strcmp(default_text(set, "Defaults", "octal"), "8") == 0);
	test_assert(strcmp(default_text(set, "Defaults", "joined"), "abc") == 0);
	test_assert(strcmp(default_text(set, "Defaults", "plain"), "") == 0);
	/* a name from the .proto file is kept as it is */
	test_assert(strcmp(field_proto(set, "Shapes", "renamed")->json_name, "CustomName") == 0);
	protobuf_c_descriptor_proto_free(set);

	/* a descriptor from older generated code has no json_name: the name
	 * is lowerCamelCase of the field's; and defaults that are not finite */
	fields = malloc(pt2__defaults__descriptor.n_fields * sizeof *fields);
	test_assert(fields != NULL);
	memcpy(fields, pt2__defaults__descriptor.fields,
	       pt2__defaults__descriptor.n_fields * sizeof *fields);
	for (i = 0; i < pt2__defaults__descriptor.n_fields; i++) {
		fields[i].json_name = NULL;
		if (strcmp(fields[i].name, "flt") == 0)
			fields[i].default_value = &f_nan;
		else if (strcmp(fields[i].name, "dbl") == 0)
			fields[i].default_value = &d_ninf;
		else if (strcmp(fields[i].name, "level2") == 0)
			fields[i].name = "snake_case_name";
	}
	copy = pt2__defaults__descriptor;
	copy.fields = fields;
	copy_list[0] = &copy;
	l.n_messages = 1;
	l.messages = copy_list;
	set = protobuf_c_file_descriptor_set_new(&l, NULL);
	test_assert(set != NULL);
	test_assert(strcmp(field_proto(set, "Defaults", "snake_case_name")->json_name,
			   "snakeCaseName") == 0);
	test_assert(strcmp(field_proto(set, "Defaults", "i32")->json_name, "i32") == 0);
	test_assert(strcmp(default_text(set, "Defaults", "flt"), "nan") == 0);
	test_assert(strcmp(default_text(set, "Defaults", "dbl"), "-inf") == 0);
	protobuf_c_descriptor_proto_free(set);
	free(fields);
}

/* A FileDescriptorSet is held to the same field numbers. */
static void
test_field_number_limit(void)
{
	static const int numbers[] = { 536870911, 536870912, 2147483647, 0, -1, 19000 };
	size_t i;

	for (i = 0; i < sizeof numbers / sizeof *numbers; i++) {
		Google__Protobuf__FileDescriptorSet set = GOOGLE__PROTOBUF__FILE_DESCRIPTOR_SET__INIT;
		Google__Protobuf__FileDescriptorProto file = GOOGLE__PROTOBUF__FILE_DESCRIPTOR_PROTO__INIT;
		Google__Protobuf__DescriptorProto message = GOOGLE__PROTOBUF__DESCRIPTOR_PROTO__INIT;
		Google__Protobuf__FieldDescriptorProto field = GOOGLE__PROTOBUF__FIELD_DESCRIPTOR_PROTO__INIT;
		Google__Protobuf__FileDescriptorProto *files[1] = { &file };
		Google__Protobuf__DescriptorProto *messages[1] = { &message };
		Google__Protobuf__FieldDescriptorProto *fields[1] = { &field };
		ProtobufCRegistry *r = protobuf_c_registry_new(NULL);
		ProtobufCRegistryResult res;
		protobuf_c_boolean ok;

		field.name = (char *) "x";
		field.has_number = 1;
		field.number = numbers[i];
		field.has_label = 1;
		field.label = GOOGLE__PROTOBUF__FIELD_DESCRIPTOR_PROTO__LABEL__LABEL_OPTIONAL;
		field.has_type = 1;
		field.type = GOOGLE__PROTOBUF__FIELD_DESCRIPTOR_PROTO__TYPE__TYPE_INT32;
		message.name = (char *) "M";
		message.n_field = 1;
		message.field = fields;
		file.name = (char *) "limit.proto";
		file.n_message_type = 1;
		file.message_type = messages;
		set.n_file = 1;
		set.file = files;
		ok = protobuf_c_registry_add_file_descriptor_set(r, &set, &res);
		test_assert(ok == (i == 0));
		test_assert(ok || res.code == PROTOBUF_C_REGISTRY_ERROR_FIELD_NUMBER);
		protobuf_c_registry_result_clear(&res);
		protobuf_c_registry_free(r);
	}
}

int
main(int argc, char **argv)
{
	size_t len, elen, glen;
	uint8_t *data, *ed, *grp;

	/* the sets of protoc, from the command line (or, for make check, from
	 * where make made them) */
	if (argc == 1) {
		static char *paths[] = { (char *) "", (char *) "t/registry/svc.desc",
					 (char *) "t/registry/editions.desc",
					 (char *) "t/registry/group.desc" };

		argc = 4;
		argv = paths;
	}
	test_assert(argc == 4);
	data = read_all(argv[1], &len);
	ed = read_all(argv[2], &elen);
	grp = read_all(argv[3], &glen);
	test_against_generated(data, len);
	test_parser_services(data, len);
	test_conflict(data, len);
	test_editions(ed, elen);
	test_group(grp, glen);
	test_damaged(data, len);
	test_damaged(ed, elen);
	test_describe_defaults();
	test_field_number_limit();
	free(data);
	free(ed);
	free(grp);
	puts("descriptor sets ok");
	return 0;
}
