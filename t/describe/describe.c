/*
 * Describing descriptors: the messages of descriptor.proto made from runtime
 * descriptors are compared with what protoc makes of the same files
 * (argv[1], from --descriptor_set_out), and written to argv[2] for protoc to
 * check.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <protobuf-c/protobuf-c-registry.h>

#include "google/protobuf/descriptor.pb-c.h"
#include "t/describe/main.pb-c.h"
#include "t/test-assert.h"

typedef Google__Protobuf__FileDescriptorSet Set;
typedef Google__Protobuf__FileDescriptorProto File;
typedef Google__Protobuf__DescriptorProto Msg;
typedef Google__Protobuf__FieldDescriptorProto Field;
typedef Google__Protobuf__EnumDescriptorProto Enum;

static int
same_str(const char *a, const char *b)
{
	return strcmp(a ? a : "", b ? b : "") == 0;
}

static int
is_proto3(const File *f)
{
	return same_str(f->syntax, "proto3");
}

static int
effective_packed(const File *file, const Field *f)
{
	if (f->options != NULL && f->options->has_packed)
		return f->options->packed;
	/* proto3 packs numbers; for other types it means nothing */
	return is_proto3(file) && f->label == 3 &&
	       f->type != 9 && f->type != 11 && f->type != 12;
}

/* The fields that share a oneof with field i, as a bit mask. */
static unsigned
oneof_mates(const Msg *m, size_t i)
{
	unsigned mask = 0;
	size_t j;

	if (!m->field[i]->has_oneof_index)
		return 0;
	for (j = 0; j < m->n_field; j++)
		if (m->field[j]->has_oneof_index &&
		    m->field[j]->oneof_index == m->field[i]->oneof_index)
			mask |= 1u << m->field[j]->number;
	return mask;
}

static const Field *
field_by_number(const Msg *m, int number, size_t *index)
{
	size_t i;

	for (i = 0; i < m->n_field; i++)
		if (m->field[i]->number == number) {
			*index = i;
			return m->field[i];
		}
	return NULL;
}

static const Msg *
message_named(Msg *const *list, size_t n, const char *name)
{
	size_t i;

	for (i = 0; i < n; i++)
		if (same_str(list[i]->name, name))
			return list[i];
	return NULL;
}

static const Enum *
enum_named(Enum *const *list, size_t n, const char *name)
{
	size_t i;

	for (i = 0; i < n; i++)
		if (same_str(list[i]->name, name))
			return list[i];
	return NULL;
}

static void
compare_enum(const Enum *want, const Enum *got)
{
	size_t i, j;

	test_assert(got != NULL);
	test_assert(want->n_value == got->n_value);
	for (i = 0; i < want->n_value; i++) {
		for (j = 0; j < got->n_value; j++)
			if (same_str(want->value[i]->name, got->value[j]->name))
				break;
		test_assert(j < got->n_value);
		test_assert(want->value[i]->number == got->value[j]->number);
	}
	test_assert((want->options && want->options->allow_alias) ==
		    (got->options && got->options->allow_alias));
}

static unsigned compared;

/* `placeholder`: only the nested types are expected */
static void
compare_message(const File *wf, const Msg *want, const File *gf,
		const Msg *got)
{
	size_t i, a, b;

	test_assert(got != NULL);
	compared++;
	if (got->n_field != 0 || want->n_field == 0)
		test_assert(want->n_field == got->n_field);
	for (i = 0; i < want->n_field && got->n_field != 0; i++) {
		const Field *w = want->field[i];
		const Field *g = field_by_number(got, w->number, &b);

		field_by_number(want, w->number, &a);
		test_assert(g != NULL);
		test_assert(same_str(w->name, g->name));
		test_assert(w->label == g->label);
		test_assert(w->type == g->type);
		test_assert(same_str(w->type_name, g->type_name));
		test_assert(same_str(w->json_name, g->json_name));
		if (w->default_value != NULL &&
		    (w->type == 1 || w->type == 2))
			test_assert(g->default_value != NULL &&
				    atof(w->default_value) ==
				    atof(g->default_value));
		else
			test_assert(same_str(w->default_value,
					     g->default_value));
		test_assert(effective_packed(wf, w) == effective_packed(gf, g));
		test_assert((w->options && w->options->deprecated) ==
			    (g->options && g->options->deprecated));
		test_assert(w->proto3_optional == g->proto3_optional);
		test_assert(oneof_mates(want, a) == oneof_mates(got, b));
	}
	test_assert((want->options && want->options->map_entry) ==
		    (got->options && got->options->map_entry));
	/* every nested type that was reached must agree */
	for (i = 0; i < got->n_nested_type; i++)
		compare_message(wf, message_named(want->nested_type,
						  want->n_nested_type,
						  got->nested_type[i]->name),
				gf, got->nested_type[i]);
	for (i = 0; i < got->n_enum_type; i++)
		compare_enum(enum_named(want->enum_type, want->n_enum_type,
					got->enum_type[i]->name),
			     got->enum_type[i]);
}

/* Compare every type of `got` with the one of the same name in `want`. */
static void
compare_sets(const Set *want, const Set *got)
{
	size_t i, j, k, m;

	for (i = 0; i < got->n_file; i++) {
		const File *g = got->file[i];

		for (j = 0; j < g->n_message_type; j++) {
			const Msg *w = NULL;

			for (k = 0; k < want->n_file && w == NULL; k++)
				if (same_str(want->file[k]->package, g->package))
					w = message_named(
						want->file[k]->message_type,
						want->file[k]->n_message_type,
						g->message_type[j]->name);
			test_assert(w != NULL);
			compare_message(want->file[k - 1], w, g,
					g->message_type[j]);
			test_assert(is_proto3(want->file[k - 1]) == is_proto3(g));
		}
		for (j = 0; j < g->n_enum_type; j++) {
			const Enum *w = NULL;

			for (k = 0; k < want->n_file && w == NULL; k++)
				if (same_str(want->file[k]->package, g->package))
					w = enum_named(want->file[k]->enum_type,
						       want->file[k]->n_enum_type,
						       g->enum_type[j]->name);
			compare_enum(w, g->enum_type[j]);
		}
		for (j = 0; j < g->n_service; j++) {
			const Google__Protobuf__ServiceDescriptorProto *gs = g->service[j];

			for (k = 0; k < want->n_file; k++) {
				const File *w = want->file[k];

				if (w->n_service == 0 ||
				    !same_str(w->package, g->package))
					continue;
				test_assert(w->service[0]->n_method == gs->n_method);
				for (m = 0; m < gs->n_method; m++) {
					const Google__Protobuf__MethodDescriptorProto
						*a = w->service[0]->method[m],
						*b = gs->method[m];

					test_assert(same_str(a->name, b->name));
					test_assert(same_str(a->input_type,
							     b->input_type));
					test_assert(same_str(a->output_type,
							     b->output_type));
					test_assert(a->client_streaming ==
						    b->client_streaming);
					test_assert(a->server_streaming ==
						    b->server_streaming);
				}
			}
		}
	}
}

/* ---- an allocator that counts, and can be made to fail ---- */

static int live_allocations;
static int allocations_left = -1;

static void *
counting_alloc(void *data, size_t size)
{
	(void) data;
	if (allocations_left == 0)
		return NULL;
	if (allocations_left > 0)
		allocations_left--;
	live_allocations++;
	return malloc(size);
}

static void
counting_free(void *data, void *p)
{
	(void) data;
	live_allocations--;
	free(p);
}

static ProtobufCAllocator counting = { counting_alloc, counting_free, NULL };

static void
test_builder(const char *want_path, const char *out_path)
{
	const ProtobufCServiceDescriptor *service = &rc__deep__thing__descriptor;
	ProtobufCDescriptorList list = { 0 };
	static uint8_t buf[1 << 16];
	size_t len, i, n_ra = 0;
	Set *want, *got;
	FILE *fp;
	int n;

	list.n_services = 1;
	list.services = &service;
	got = protobuf_c_file_descriptor_set_new(&list, &counting);
	test_assert(got != NULL);

	fp = fopen(want_path, "rb");
	test_assert(fp != NULL);
	len = fread(buf, 1, sizeof buf, fp);
	test_assert(len > 0 && len < sizeof buf);
	fclose(fp);
	want = google__protobuf__file_descriptor_set__unpack(NULL, len, buf);
	test_assert(want != NULL);
	compare_sets(want, got);
	test_assert(compared >= 8);

	/* the cycle between ra and rb splits them; rc.deep is one file */
	for (i = 0; i < got->n_file; i++)
		if (same_str(got->file[i]->package, "ra"))
			n_ra++;
		else if (same_str(got->file[i]->package, "rc.deep"))
			test_assert(got->file[i]->n_service == 1);
	test_assert(n_ra == 2);
	test_assert(got->n_file == 5);

	len = google__protobuf__file_descriptor_set__get_packed_size(got);
	test_assert(len < sizeof buf);
	google__protobuf__file_descriptor_set__pack(got, buf);
	fp = fopen(out_path, "wb");
	test_assert(fp != NULL && fwrite(buf, 1, len, fp) == len);
	fclose(fp);

	google__protobuf__file_descriptor_set__free_unpacked(want, NULL);
	protobuf_c_descriptor_proto_free(got);
	test_assert(live_allocations == 0);

	/* every allocation can fail, and nothing is left behind */
	for (n = 0; ; n++) {
		allocations_left = n;
		got = protobuf_c_file_descriptor_set_new(&list, &counting);
		if (got != NULL)
			break;
		test_assert(live_allocations == 0);
	}
	allocations_left = -1;
	protobuf_c_descriptor_proto_free(got);
	test_assert(live_allocations == 0 && n > 50);

	{
		Google__Protobuf__DescriptorProto *m =
			protobuf_c_descriptor_proto_new(
				&rc__deep__req__descriptor, &counting);
		Google__Protobuf__EnumDescriptorProto *e =
			protobuf_c_enum_descriptor_proto_new(
				&rc__deep__mood__descriptor, &counting);
		Google__Protobuf__ServiceDescriptorProto *s =
			protobuf_c_service_descriptor_proto_new(
				service, &counting);

		test_assert(m != NULL && e != NULL && s != NULL);
		test_assert(same_str(m->name, "Req") && m->n_nested_type == 1);
		test_assert(m->nested_type[0]->options->map_entry);
		test_assert(e->n_value == 3 && e->value[0]->number == 0);
		test_assert(s->n_method == 4 && s->method[3]->client_streaming);
		protobuf_c_descriptor_proto_free(m);
		protobuf_c_descriptor_proto_free(e);
		protobuf_c_descriptor_proto_free(s);
		protobuf_c_descriptor_proto_free(NULL);
		test_assert(live_allocations == 0);
	}
	puts("descriptor building ok");
}

/* ---- the service ---- */

int
main(int argc, char **argv)
{
	/* by default, where make check puts them */
	if (argc == 1) {
		static char *paths[] = { (char *) "", (char *) "t/describe/protoc.desc",
					 (char *) "t/describe/ours.desc" };

		argc = 3;
		argv = paths;
	}
	test_assert(argc == 3);
	test_builder(argv[1], argv[2]);
	return 0;
}
