/*
 * Paths of protobuf-c 1.x that the other tests do not reach: malformed input
 * to protobuf_c_message_unpack(), every allocation failing in turn, the
 * lookups that find nothing, and the generated service's init and destroy.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "t/coverage/coverage.pb-c.h"
#include "t/test.pb-c.h"
#include "t/test-full.pb-c.h"

/* ---- an allocator that counts, and can be made to fail ---- */

static int live;
static int fail_at = -1;	/* the allocation that fails; -1: none */
static int n_allocs;

static void *
counting_alloc(void *data, size_t size)
{
	(void) data;
	if (n_allocs++ == fail_at)
		return NULL;
	live++;
	return malloc(size);
}

static void
counting_free(void *data, void *p)
{
	(void) data;
	if (p != NULL)
		live--;
	free(p);
}

static ProtobufCAllocator counting = { counting_alloc, counting_free, NULL };

/* ---- malformed input ---- */

static void
must_fail(const ProtobufCMessageDescriptor *d, const uint8_t *data, size_t len)
{
	ProtobufCMessage *m = protobuf_c_message_unpack(d, &counting, len, data);

	if (m != NULL) {
		fprintf(stderr, "%s: accepted what should fail\n", d->name);
		assert(0);
	}
	assert(live == 0);
}

static void
may_succeed(const ProtobufCMessageDescriptor *d, const uint8_t *data, size_t len)
{
	ProtobufCMessage *m = protobuf_c_message_unpack(d, &counting, len, data);

	if (m != NULL)
		protobuf_c_message_free_unpacked(m, &counting);
	assert(live == 0);
}

static void
test_malformed(void)
{
	const ProtobufCMessageDescriptor *packed = &foo__test_mess_packed__descriptor;
	const ProtobufCMessageDescriptor *mess = &foo__test_mess__descriptor;
	/* packed arrays whose length is not a multiple of the element size */
	static const uint8_t sfixed32_len3[] = { 0x1a, 0x03, 1, 2, 3 };
	static const uint8_t sfixed64_len7[] = { 0x32, 0x07, 1, 2, 3, 4, 5, 6, 7 };
	static const uint8_t float_len2[] = { 0x5a, 0x02, 1, 2 };
	static const uint8_t double_len9[] = { 0x62, 0x09, 1, 2, 3, 4, 5, 6, 7, 8, 9 };
	/* a packed array that runs out in the middle of an element */
	static const uint8_t bool_cut[] = { 0x6a, 0x01, 0x80 };
	static const uint8_t int32_cut[] = { 0x0a, 0x02, 0x01, 0x80 };
	/* lengths longer than what is left */
	static const uint8_t packed_long[] = { 0x0a, 0x7f, 0x01 };
	static const uint8_t string_long[] = { 0x82, 0x01, 0x10, 'a' };
	static const uint8_t bytes_long[] = { 0x8a, 0x01, 0xff, 0xff, 0xff, 0xff, 0x0f };
	static const uint8_t message_long[] = { 0x92, 0x01, 0x05, 0x20 };
	/* a length that does not fit in 32 bits */
	static const uint8_t length_huge[] = { 0x82, 0x01, 0xff, 0xff, 0xff, 0xff, 0xff, 0x01 };
	/* a tag that is cut off, a varint that never ends, a wire type that
	 * does not exist */
	static const uint8_t tag_cut[] = { 0x80 };
	static const uint8_t varint_endless[] = { 0x08, 0xff, 0xff, 0xff, 0xff, 0xff,
						  0xff, 0xff, 0xff, 0xff, 0xff, 0x01 };
	static const uint8_t wire_type_6[] = { 0x0e, 0x01 };
	/* a required field that is not there; one with the wrong type */
	static const uint8_t no_required[] = { 0x30, 0x01 };	/* val1 only */
	static const uint8_t message_missing_required[] = { 0x92, 0x01, 0x02, 0x30, 0x01 };

	must_fail(packed, sfixed32_len3, sizeof sfixed32_len3);
	must_fail(packed, sfixed64_len7, sizeof sfixed64_len7);
	must_fail(packed, float_len2, sizeof float_len2);
	must_fail(packed, double_len9, sizeof double_len9);
	must_fail(packed, bool_cut, sizeof bool_cut);
	must_fail(packed, int32_cut, sizeof int32_cut);
	must_fail(packed, packed_long, sizeof packed_long);
	must_fail(mess, string_long, sizeof string_long);
	must_fail(mess, bytes_long, sizeof bytes_long);
	must_fail(mess, message_long, sizeof message_long);
	must_fail(mess, length_huge, sizeof length_huge);
	must_fail(mess, tag_cut, sizeof tag_cut);
	must_fail(mess, varint_endless, sizeof varint_endless);
	may_succeed(mess, wire_type_6, sizeof wire_type_6);
	must_fail(&foo__sub_mess__descriptor, no_required, sizeof no_required);
	must_fail(mess, message_missing_required, sizeof message_missing_required);
}

/* a member of a oneof set twice, a message set twice, a field with the wrong
 * wire type */
static void
test_repeated_members(void)
{
	/* test_string = "a", then test_int32 = 5 */
	static const uint8_t oneof_twice[] = { 0x82, 0x01, 0x01, 'a', 0x08, 0x05 };
	/* test_message = {test: 1}, then test_message = {test: 2, val1: 3} */
	static const uint8_t oneof_msg_twice[] = {
		0x92, 0x01, 0x02, 0x20, 0x01, 0x92, 0x01, 0x04, 0x20, 0x02, 0x30, 0x03 };
	/* an optional message that comes twice is merged */
	static const uint8_t opt_msg_twice[] = {
		0x92, 0x01, 0x02, 0x20, 0x01, 0x92, 0x01, 0x04, 0x20, 0x02, 0x30, 0x03 };
	/* fields of a wire type that the field does not have, whatever happens
	 * to them; and an unknown field */
	static const uint8_t wrong_wire[] = { 0x0d, 1, 2, 3, 4, 0x09, 1, 2, 3, 4, 5, 6, 7, 8,
					      0x0a, 0x01, 0x00 };
	static const uint8_t unknown_field[] = { 0x08, 0x01, 0xf8, 0x07, 0x01 };
	ProtobufCMessage *m;
	Foo__TestMessOneof *o;
	Foo__TestMessOptional *opt;

	m = protobuf_c_message_unpack(&foo__test_mess_oneof__descriptor, &counting,
				      sizeof oneof_twice, oneof_twice);
	assert(m != NULL);
	o = (Foo__TestMessOneof *) m;
	assert(o->test_oneof_case == FOO__TEST_MESS_ONEOF__TEST_ONEOF_TEST_INT32 &&
	       o->test_int32 == 5);
	protobuf_c_message_free_unpacked(m, &counting);

	m = protobuf_c_message_unpack(&foo__test_mess_oneof__descriptor, &counting,
				      sizeof oneof_msg_twice, oneof_msg_twice);
	assert(m != NULL);
	o = (Foo__TestMessOneof *) m;
	assert(o->test_oneof_case == FOO__TEST_MESS_ONEOF__TEST_ONEOF_TEST_MESSAGE &&
	       o->test_message->test == 2 && o->test_message->val1 == 3);
	protobuf_c_message_free_unpacked(m, &counting);

	m = protobuf_c_message_unpack(&foo__test_mess_optional__descriptor, &counting,
				      sizeof opt_msg_twice, opt_msg_twice);
	assert(m != NULL);
	opt = (Foo__TestMessOptional *) m;
	assert(opt->test_message != NULL && opt->test_message->test == 2 &&
	       opt->test_message->val1 == 3);
	protobuf_c_message_free_unpacked(m, &counting);

	may_succeed(&foo__test_mess__descriptor, wrong_wire, sizeof wrong_wire);
	m = protobuf_c_message_unpack(&foo__test_mess__descriptor, &counting,
				      sizeof unknown_field, unknown_field);
	assert(m != NULL && m->n_unknown_fields == 1);
	protobuf_c_message_free_unpacked(m, &counting);
	assert(live == 0);
}

/* every prefix of valid input, and every byte of it damaged */
static void
sweep(const ProtobufCMessageDescriptor *d, const uint8_t *seed, size_t len)
{
	static const uint8_t xors[] = { 0x01, 0x80, 0xff, 0x7f };
	uint8_t *copy = malloc(len + 1);
	size_t i, k;

	assert(copy != NULL);
	for (i = 0; i <= len; i++)
		may_succeed(d, seed, i);
	for (i = 0; i < len; i++)
		for (k = 0; k < sizeof xors; k++) {
			memcpy(copy, seed, len);
			copy[i] ^= xors[k];
			may_succeed(d, copy, len);
		}
	free(copy);
}

static void
test_sweeps(void)
{
	/* test_int32 [150], sint32, sfixed32, int64 [-1], uint32, fixed32,
	 * fixed64, float, double, bool, enums, string, bytes, a message */
	static const uint8_t mess[] = {
		0x08, 0x96, 0x01, 0x10, 0x03, 0x1d, 0x01, 0x00, 0x00, 0x00,
		0x20, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x01,
		0x38, 0x07, 0x45, 0x04, 0x00, 0x00, 0x00,
		0x51, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x5d, 0x00, 0x00, 0x80, 0x3f, 0x61, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xf0, 0x3f,
		0x68, 0x01, 0x70, 0x01, 0x78, 0x02,
		0x82, 0x01, 0x02, 'h', 'i', 0x8a, 0x01, 0x02, 0x00, 0x01,
		0x92, 0x01, 0x07, 0x20, 0x05, 0x30, 0x01, 0x40, 0x02, 0x40, 0x03 };
	static const uint8_t packed[] = {
		0x0a, 0x03, 0x01, 0x96, 0x01, 0x12, 0x02, 0x02, 0x04,
		0x1a, 0x08, 1, 0, 0, 0, 2, 0, 0, 0,
		0x22, 0x02, 0xff, 0x01, 0x42, 0x04, 1, 0, 0, 0,
		0x4a, 0x03, 0x01, 0x02, 0x03,
		0x5a, 0x04, 0, 0, 0x80, 0x3f, 0x68, 0x00,
		0x6a, 0x02, 0x01, 0x00, 0x72, 0x02, 0x00, 0x01, 0x7a, 0x01, 0x02 };
	static const uint8_t optional[] = {
		0x08, 0x01, 0x30, 0x02, 0x82, 0x01, 0x01, 'x', 0x92, 0x01, 0x02, 0x20, 0x09 };

	sweep(&foo__test_mess__descriptor, mess, sizeof mess);
	sweep(&foo__test_mess_packed__descriptor, packed, sizeof packed);
	sweep(&foo__test_mess_optional__descriptor, optional, sizeof optional);
	sweep(&foo__test_mess_oneof__descriptor, mess, sizeof mess);
	sweep(&foo__sub_mess__descriptor, mess + sizeof mess - 5, 5);
}

/* every allocation fails in turn, and nothing is left behind */
static void
test_allocation_failures(void)
{
	static const uint8_t input[] = {
		0x08, 0x01, 0x08, 0x02, 0x82, 0x01, 0x02, 'h', 'i', 0x8a, 0x01, 0x01, 0x00,
		0x92, 0x01, 0x10, 0x20, 0x05, 0x30, 0x01,
		0x4a, 0x0a, 0x08, 0x01, 0x1a, 0x02, 'h', 'i', 0x22, 0x02, 0x01, 0x02,
		0x82, 0x01, 0x01, 'z', 0xf8, 0x07, 0x01 };
	int n;

	for (n = 0; n < 100; n++) {
		ProtobufCMessage *m;

		n_allocs = 0;
		fail_at = n;
		m = protobuf_c_message_unpack(&foo__test_mess__descriptor, &counting,
					      sizeof input, input);
		fail_at = -1;
		if (m != NULL) {
			protobuf_c_message_free_unpacked(m, &counting);
			assert(live == 0);
			break;
		}
		assert(live == 0);
	}
	assert(n > 3 && n < 100);
}

/* ---- lookups that find nothing, and services made by generated code ---- */

static void
test_lookups(void)
{
	const ProtobufCMessageDescriptor *d = &foo__test_mess_optional__descriptor;
	const ProtobufCEnumDescriptor *e = &foo__test_enum__descriptor;
	const ProtobufCServiceDescriptor *s = &foo__dir_lookup__descriptor;

	assert(protobuf_c_message_descriptor_get_field_by_name(d, "nope") == NULL);
	assert(protobuf_c_message_descriptor_get_field_by_name(d, "aaa") == NULL);
	assert(protobuf_c_message_descriptor_get_field_by_name(d, "zzz") == NULL);
	assert(protobuf_c_message_descriptor_get_field(d, 0) == NULL);
	assert(protobuf_c_message_descriptor_get_field(d, 99999) == NULL);
	assert(protobuf_c_message_descriptor_get_field(d, 1) != NULL);
	assert(protobuf_c_enum_descriptor_get_value_by_name(e, "NOPE") == NULL);
	assert(protobuf_c_enum_descriptor_get_value_by_name(e, "AAAA") == NULL);
	assert(protobuf_c_enum_descriptor_get_value_by_name(e, "ZZZZ") == NULL);
	assert(protobuf_c_enum_descriptor_get_value(e, 123456) == NULL && protobuf_c_enum_descriptor_get_value(e, -123456) != NULL);
	assert(protobuf_c_enum_descriptor_get_value(e, -123457) == NULL);
	assert(protobuf_c_service_descriptor_get_method_by_name(s, "ByName") == &s->methods[0]);
	assert(protobuf_c_service_descriptor_get_method_by_name(s, "Nope") == NULL);
	assert(protobuf_c_service_descriptor_get_method_by_name(s, "AAA") == NULL);
	assert(protobuf_c_service_descriptor_get_method_by_name(s, "ZZZ") == NULL);
}

static int destroyed;
static int by_name_calls;

static void
dir_destroy(Foo__DirLookup_Service *s)
{
	(void) s;
	destroyed++;
}

static void
by_name(Foo__DirLookup_Service *s, const Foo__Name *name,
	Foo__LookupResult_Closure closure, void *closure_data)
{
	(void) s;
	(void) name;
	by_name_calls++;
	closure(NULL, closure_data);
}

static void
on_result(const Foo__LookupResult *r, void *data)
{
	(void) r;
	(*(int *) data)++;
}

static void
test_service(void)
{
	Foo__DirLookup_Service svc;
	Foo__Name name = FOO__NAME__INIT;
	int got = 0;

	foo__dir_lookup__init(&svc, dir_destroy);
	assert(svc.base.descriptor == &foo__dir_lookup__descriptor);
	svc.by_name = by_name;
	foo__dir_lookup__by_name(&svc.base, &name, on_result, &got);
	assert(got == 1 && by_name_calls == 1);
	protobuf_c_service_destroy(&svc.base);
	assert(destroyed == 1);
}

/* ---- a oneof whose selected member holds nothing ---- */

typedef struct {
	ProtobufCBuffer base;
	uint8_t data[64];
	size_t len;
} Collect;

static void
collect(ProtobufCBuffer *buffer, size_t len, const uint8_t *data)
{
	Collect *c = (Collect *) buffer;

	assert(c->len + len <= sizeof c->data);
	memcpy(c->data + c->len, data, len);
	c->len += len;
}

/* The three ways of packing agree on `want`. */
static void
packs_as(const Coverage__Choice *m, const void *want, size_t want_len)
{
	uint8_t buf[64];
	Collect c = { { collect }, { 0 }, 0 };

	assert(coverage__choice__get_packed_size(m) == want_len);
	assert(coverage__choice__pack(m, buf) == want_len);
	assert(memcmp(buf, want, want_len) == 0);
	assert(coverage__choice__pack_to_buffer(m, &c.base) == want_len);
	assert(c.len == want_len && memcmp(c.data, want, want_len) == 0);
}

static void
test_oneof_holding_nothing(void)
{
	const ProtobufCFieldDescriptor *text =
		protobuf_c_message_descriptor_get_field_by_name(
			&coverage__choice__descriptor, "text");
	Coverage__Choice m = COVERAGE__CHOICE__INIT;
	Coverage__Sub sub = COVERAGE__SUB__INIT;
	char own[] = "dflt";

	/* a string, a message or a plain string that is NULL: nothing */
	m.which_case = COVERAGE__CHOICE__WHICH_TEXT;
	m.text = NULL;
	packs_as(&m, "", 0);
	m.which_case = COVERAGE__CHOICE__WHICH_SUB;
	m.sub = NULL;
	packs_as(&m, "", 0);
	m.which_case = COVERAGE__CHOICE__WHICH_PLAIN;
	m.plain = NULL;
	packs_as(&m, "", 0);

	/* the descriptor's own default is left out too (protoc's C++ would
	 * write it: the member is selected), but not an equal string of ours */
	assert(text != NULL && text->default_value != NULL);
	m.which_case = COVERAGE__CHOICE__WHICH_TEXT;
	m.text = (char *) text->default_value;
	packs_as(&m, "", 0);
	m.text = own;
	packs_as(&m, "\x0a\x04" "dflt", 6);

	/* a selected member that is not a pointer is written whatever it is */
	m.which_case = COVERAGE__CHOICE__WHICH_NUMBER;
	m.number = 7;
	packs_as(&m, "\x28\x07", 2);
	m.number = 0;
	packs_as(&m, "\x28\x00", 2);
	m.which_case = COVERAGE__CHOICE__WHICH_BLOB;
	m.blob.len = 0;
	m.blob.data = NULL;
	packs_as(&m, "\x22\x00", 2);
	m.which_case = COVERAGE__CHOICE__WHICH_SUB;
	m.sub = &sub;
	packs_as(&m, "\x12\x00", 2);
}

/* ---- finding a method by its name ---- */

static void
every_method_is_found(const ProtobufCServiceDescriptor *s)
{
	unsigned i, k;

	for (i = 0; i < s->n_methods; i++) {
		const char *name = s->methods[i].name;
		char near[64];
		size_t n = strlen(name);

		assert(protobuf_c_service_descriptor_get_method_by_name(s, name) ==
		       &s->methods[i]);
		/* names just before and after it are found only if they are
		 * methods too */
		for (k = 0; k < 3; k++) {
			const ProtobufCMethodDescriptor *found;

			memcpy(near, name, n + 1);
			if (k == 0)
				near[n - 1] = 0;		/* shorter */
			else if (k == 1)
				strcpy(near + n, "x");		/* longer */
			else
				near[n - 1]++;			/* the next letter */
			found = protobuf_c_service_descriptor_get_method_by_name(s, near);
			assert(found == NULL || strcmp(found->name, near) == 0);
		}
	}
	assert(protobuf_c_service_descriptor_get_method_by_name(s, "") == NULL);
	assert(protobuf_c_service_descriptor_get_method_by_name(s, "0") == NULL);
	assert(protobuf_c_service_descriptor_get_method_by_name(s, "~") == NULL);
	assert(protobuf_c_service_descriptor_get_method_by_name(s, "Nope") == NULL);
}

static void
test_method_names(void)
{
	assert(protobuf_c_service_descriptor_get_method_by_name(NULL, "Get") == NULL);
	assert(coverage__many__descriptor.n_methods == 22);
	every_method_is_found(&coverage__many__descriptor);
	every_method_is_found(&coverage__one__descriptor);
	every_method_is_found(&coverage__two__descriptor);
}

int
main(void)
{
	test_malformed();
	test_repeated_members();
	test_sweeps();
	test_allocation_failures();
	test_lookups();
	test_service();
	test_oneof_holding_nothing();
	test_method_names();
	puts("coverage: ok");
	return 0;
}
