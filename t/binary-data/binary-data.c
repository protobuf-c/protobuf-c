/*
 * Tests for the field option represented_as_binary_data: the field keeps its
 * type in the descriptor (string, message) and is stored as a
 * ProtobufCBinaryData; the wire format is the one of an ordinary field.
 */

/* the asserts do real work (packing...): keep them in release builds */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "t/binary-data/binary-data.pb-c.h"
#include "t/binary-data/binary-data-proto2.pb-c.h"
#include "t/binary-data/no-default-instance.pb-c.h"

static ProtobufCBinaryData
bd(const char *s)
{
	ProtobufCBinaryData r;

	r.len = strlen(s);
	r.data = (uint8_t *) s;
	return r;
}

static const ProtobufCFieldDescriptor *
field_named(const ProtobufCMessageDescriptor *d, const char *name)
{
	const ProtobufCFieldDescriptor *f =
		protobuf_c_message_descriptor_get_field_by_name(d, name);

	assert(f != NULL);
	return f;
}

/* the same message as bd__msg and as bd__plain, on the wire */
static void
test_descriptors(void)
{
	const ProtobufCMessageDescriptor *d = &bd__msg__descriptor;
	const unsigned F = PROTOBUF_C_FIELD_FLAG_REPRESENTED_AS_BINARY_DATA;

	assert(field_named(d, "str")->type == PROTOBUF_C_TYPE_STRING);
	assert(field_named(d, "str")->flags & F);
	assert(field_named(d, "blob")->type == PROTOBUF_C_TYPE_BYTES);
	assert(field_named(d, "blob")->flags & F);
	assert(field_named(d, "inner")->type == PROTOBUF_C_TYPE_MESSAGE);
	assert(field_named(d, "inner")->flags & F);
	assert(field_named(d, "inner")->descriptor == &bd__inner__descriptor);
	assert(field_named(d, "strs")->type == PROTOBUF_C_TYPE_STRING);
	assert(field_named(d, "strs")->flags & F);
	assert(field_named(d, "o_str")->type == PROTOBUF_C_TYPE_STRING);
	assert(field_named(d, "o_str")->flags & F);
	assert(field_named(d, "inners")->flags & F);
	/* fields without the option are unchanged */
	assert(!(field_named(d, "plain")->flags & F));
	assert(!(field_named(d, "o_int")->flags & F));
	assert(!(field_named(&bd__plain__descriptor, "str")->flags & F));

	/* string_as_bytes stays what it was: a bytes field for everyone */
	assert(field_named(&bd2__msg__descriptor, "old")->type == PROTOBUF_C_TYPE_BYTES);
	assert(!(field_named(&bd2__msg__descriptor, "old")->flags & F));
	assert(field_named(&bd2__msg__descriptor, "d")->type == PROTOBUF_C_TYPE_STRING);
	assert(field_named(&bd2__msg__descriptor, "d")->flags & F);
}

static void
check_same_wire(const uint8_t *a, size_t alen, const uint8_t *b, size_t blen)
{
	if (alen != blen || memcmp(a, b, alen) != 0) {
		size_t i;

		fprintf(stderr, "wire differs:\n a:");
		for (i = 0; i < alen; i++) fprintf(stderr, " %02x", a[i]);
		fprintf(stderr, "\n b:");
		for (i = 0; i < blen; i++) fprintf(stderr, " %02x", b[i]);
		fprintf(stderr, "\n");
		abort();
	}
}

static void
test_wire_and_roundtrip(void)
{
	/* a binary-data message with every kind of field... */
	Bd__Inner in = BD__INNER__INIT;
	uint8_t inner_wire[64];
	size_t inner_len;
	ProtobufCBinaryData strs[2] = { bd("one"), bd("t\xc3\xa9") };
	Bd__Msg m = BD__MSG__INIT;
	Bd__Plain p = BD__PLAIN__INIT;
	char *pstrs[2] = { "one", "t\xc3\xa9" };
	Bd__Inner in2 = BD__INNER__INIT;
	Bd__Inner *pinners[2] = { &in, &in2 };
	ProtobufCBinaryData inners[2];
	uint8_t inner2_wire[64];
	size_t inner2_len;
	uint8_t *a, *b;
	size_t alen, blen;
	Bd__Msg *back;

	in.x = 5;
	in.s = "inside";
	inner_len = bd__inner__pack(&in, inner_wire);
	in2.x = -1;
	in2.s = "";
	inner2_len = bd__inner__pack(&in2, inner2_wire);
	inners[0].len = inner_len;
	inners[0].data = inner_wire;
	inners[1].len = inner2_len;
	inners[1].data = inner2_wire;

	m.str = bd("hello");
	m.blob = bd("\x01\x02\xff");
	m.inner.len = inner_len;
	m.inner.data = inner_wire;
	m.n_strs = 2;
	m.strs = strs;
	m.n_inners = 2;
	m.inners = inners;
	m.o_case = BD__MSG__O_O_STR;
	m.o_str = bd("chosen");
	m.plain = "ordinary";

	/* ...and the same in ordinary types */
	p.str = "hello";
	p.blob.len = 3;
	p.blob.data = (uint8_t *) "\x01\x02\xff";
	p.inner = &in;
	p.n_strs = 2;
	p.strs = pstrs;
	p.n_inners = 2;
	p.inners = pinners;
	p.o_case = BD__PLAIN__O_O_STR;
	p.o_str = "chosen";
	p.plain = "ordinary";

	alen = bd__msg__get_packed_size(&m);
	blen = bd__plain__get_packed_size(&p);
	assert(alen == blen);
	a = malloc(alen);
	b = malloc(blen);
	assert(bd__msg__pack(&m, a) == alen);
	assert(bd__plain__pack(&p, b) == blen);
	check_same_wire(a, alen, b, blen);

	/* pack_to_buffer agrees */
	{
		uint8_t pad[16];
		ProtobufCBufferSimple buf = PROTOBUF_C_BUFFER_SIMPLE_INIT(pad);

		bd__msg__pack_to_buffer(&m, (ProtobufCBuffer *) &buf);
		check_same_wire(buf.data, buf.len, b, blen);
		PROTOBUF_C_BUFFER_SIMPLE_CLEAR(&buf);
	}

	/* unpack what the ordinary message wrote */
	back = bd__msg__unpack(NULL, blen, b);
	assert(back != NULL);
	assert(back->str.len == 5 && memcmp(back->str.data, "hello", 5) == 0);
	assert(back->blob.len == 3 && memcmp(back->blob.data, "\x01\x02\xff", 3) == 0);
	assert(back->inner.len == inner_len && memcmp(back->inner.data, inner_wire, inner_len) == 0);
	assert(back->n_strs == 2 && back->strs[1].len == 3 &&
	       memcmp(back->strs[1].data, "t\xc3\xa9", 3) == 0);
	assert(back->n_inners == 2 && back->inners[1].len == inner2_len);
	assert(back->o_case == BD__MSG__O_O_STR);
	assert(back->o_str.len == 6 && memcmp(back->o_str.data, "chosen", 6) == 0);
	assert(strcmp(back->plain, "ordinary") == 0);
	/* the message kept as bytes can still be read when wanted */
	{
		Bd__Inner *i = bd__inner__unpack(NULL, back->inner.len, back->inner.data);

		assert(i != NULL && i->x == 5 && strcmp(i->s, "inside") == 0);
		bd__inner__free_unpacked(i, NULL);
	}
	assert(protobuf_c_message_validate_utf8(&back->base, NULL));
	/* a contiguous copy, used after the original is gone */
	{
		ProtobufCMessage *copy = protobuf_c_message_copy_contiguous(&back->base, NULL);
		uint8_t *again = malloc(blen);

		assert(copy != NULL && again != NULL);
		bd__msg__free_unpacked(back, NULL);
		assert(protobuf_c_message_get_packed_size(copy) == blen);
		assert(protobuf_c_message_pack(copy, again) == blen);
		check_same_wire(again, blen, b, blen);
		free(again);
		free(copy);
	}

	/* and the other way round */
	{
		Bd__Plain *pb = bd__plain__unpack(NULL, alen, a);

		assert(pb != NULL && strcmp(pb->str, "hello") == 0 && pb->inner->x == 5);
		bd__plain__free_unpacked(pb, NULL);
	}
	free(a);
	free(b);
}

static void
test_empty_and_merge(void)
{
	/* nothing set: nothing written, and unpacking nothing gives empties */
	Bd__Msg m = BD__MSG__INIT;
	Bd__Msg *back;
	uint8_t two_strs[] = { 0x0a, 1, 'a', 0x0a, 1, 'b' };	/* str twice: last wins */

	assert(bd__msg__get_packed_size(&m) == 0);
	back = bd__msg__unpack(NULL, 0, (const uint8_t *) "");
	assert(back != NULL && back->str.len == 0 && back->n_strs == 0 &&
	       back->o_case == BD__MSG__O__NOT_SET);
	bd__msg__free_unpacked(back, NULL);

	back = bd__msg__unpack(NULL, sizeof two_strs, two_strs);
	assert(back != NULL && back->str.len == 1 && back->str.data[0] == 'b');
	bd__msg__free_unpacked(back, NULL);
}

/* A message stored as binary data is still a message: an empty one is there,
 * and one that comes again is merged with what came before. */
static void
test_binary_messages(void)
{
	static const uint8_t empty[] = { 0x1a, 0x00 };
	/* inner {x: 1}, inner {s: "a"} */
	static const uint8_t twice[] = { 0x1a, 0x02, 0x08, 0x01,
					 0x1a, 0x03, 0x12, 0x01, 'a' };
	static const uint8_t empty_then_x[] = { 0x1a, 0x00, 0x1a, 0x02, 0x08, 0x05 };
	static const uint8_t x_then_empty[] = { 0x1a, 0x02, 0x08, 0x05, 0x1a, 0x00 };
	/* msg { inner {x: 1} }, msg { inner {s: "a"} }: the two msg are merged */
	static const uint8_t wrapped[] = {
		0x0a, 0x04, 0x1a, 0x02, 0x08, 0x01,
		0x0a, 0x05, 0x1a, 0x03, 0x12, 0x01, 'a' };
	static const uint8_t wrapped_empty_first[] = {
		0x0a, 0x02, 0x1a, 0x00, 0x0a, 0x04, 0x1a, 0x02, 0x08, 0x07 };
	static const uint8_t wrapped_empty_last[] = {
		0x0a, 0x04, 0x1a, 0x02, 0x08, 0x07, 0x0a, 0x02, 0x1a, 0x00 };
	static const uint8_t wrapped_only_first[] = {
		0x0a, 0x04, 0x1a, 0x02, 0x08, 0x07, 0x0a, 0x00 };
	static const uint8_t empty_elements[] = { 0x4a, 0x00, 0x4a, 0x00 };
	Bd__Msg m = BD__MSG__INIT, *u, *copy;
	Bd__Wrap *w;
	Bd__Inner *in;
	uint8_t buf[64];
	size_t n;

	/* nothing set: not written; an empty message: written */
	assert(bd__msg__get_packed_size(&m) == 0);
	m.inner.data = (uint8_t *) protobuf_c_empty_string;
	assert(bd__msg__pack(&m, buf) == 2 && memcmp(buf, empty, 2) == 0);

	u = bd__msg__unpack(NULL, sizeof empty, empty);
	assert(u != NULL && u->inner.data != NULL && u->inner.len == 0);
	assert(bd__msg__pack(u, buf) == 2 && memcmp(buf, empty, 2) == 0);
	copy = (Bd__Msg *) protobuf_c_message_copy_contiguous(&u->base, NULL);
	assert(copy != NULL && bd__msg__pack(copy, buf) == 2);
	free(copy);
	bd__msg__free_unpacked(u, NULL);

	u = bd__msg__unpack(NULL, sizeof twice, twice);
	assert(u != NULL && u->inner.len == 5);
	in = bd__inner__unpack(NULL, u->inner.len, u->inner.data);
	assert(in != NULL && in->x == 1 && strcmp(in->s, "a") == 0);
	bd__inner__free_unpacked(in, NULL);
	bd__msg__free_unpacked(u, NULL);

	u = bd__msg__unpack(NULL, sizeof empty_then_x, empty_then_x);
	assert(u != NULL && u->inner.len == 2 && u->inner.data[1] == 5);
	bd__msg__free_unpacked(u, NULL);
	u = bd__msg__unpack(NULL, sizeof x_then_empty, x_then_empty);
	assert(u != NULL && u->inner.len == 2 && u->inner.data[1] == 5);
	bd__msg__free_unpacked(u, NULL);

	w = bd__wrap__unpack(NULL, sizeof wrapped, wrapped);
	assert(w != NULL && w->msg->inner.len == 5);
	in = bd__inner__unpack(NULL, w->msg->inner.len, w->msg->inner.data);
	assert(in != NULL && in->x == 1 && strcmp(in->s, "a") == 0);
	bd__inner__free_unpacked(in, NULL);
	bd__wrap__free_unpacked(w, NULL);
	w = bd__wrap__unpack(NULL, sizeof wrapped_empty_first, wrapped_empty_first);
	assert(w != NULL && w->msg->inner.len == 2 && w->msg->inner.data[1] == 7);
	bd__wrap__free_unpacked(w, NULL);
	w = bd__wrap__unpack(NULL, sizeof wrapped_empty_last, wrapped_empty_last);
	assert(w != NULL && w->msg->inner.len == 2 && w->msg->inner.data[1] == 7);
	bd__wrap__free_unpacked(w, NULL);
	w = bd__wrap__unpack(NULL, sizeof wrapped_only_first, wrapped_only_first);
	assert(w != NULL && w->msg->inner.len == 2 && w->msg->inner.data[1] == 7);
	bd__wrap__free_unpacked(w, NULL);

	/* elements of a repeated field are there by being counted */
	u = bd__msg__unpack(NULL, sizeof empty_elements, empty_elements);
	assert(u != NULL && u->n_inners == 2 && u->inners[0].len == 0);
	assert(bd__msg__pack(u, buf) == sizeof empty_elements);
	bd__msg__free_unpacked(u, NULL);

	/* a required one must be there, though it may be empty */
	{
		Bd2__Req r = BD2__REQ__INIT, *back;
		static const uint8_t present[] = { 0x0a, 0x00 };

		assert(!protobuf_c_message_check(&r.base));
		r.sub.data = (uint8_t *) protobuf_c_empty_string;
		assert(protobuf_c_message_check(&r.base));
		n = bd2__req__pack(&r, buf);
		assert(n == 2 && memcmp(buf, present, 2) == 0);
		back = bd2__req__unpack(NULL, n, buf);
		assert(back != NULL && protobuf_c_message_check(&back->base));
		bd2__req__free_unpacked(back, NULL);
		assert(bd2__req__unpack(NULL, 0, buf) == NULL);
	}
}

static void
test_utf8(void)
{
	/* string fields (proto3: validated) refuse bad UTF-8 as binary data */
	uint8_t bad_str[] = { 0x0a, 2, 0xc3, 0x28 };		/* str */
	uint8_t bad_strs[] = { 0x22, 1, 0xff };			/* strs */
	uint8_t bad_oneof[] = { 0x32, 1, 0x80 };		/* o_str */
	uint8_t bad_blob[] = { 0x12, 2, 0xc3, 0x28 };		/* blob: any bytes */
	uint8_t bad_inner[] = { 0x1a, 2, 0xff, 0xff };		/* inner: not parsed */
	Bd__Msg *m;
	Bd__Msg unchecked = BD__MSG__INIT;
	const ProtobufCFieldDescriptor *bad = NULL;

	assert(bd__msg__unpack(NULL, sizeof bad_str, bad_str) == NULL);
	assert(bd__msg__unpack(NULL, sizeof bad_strs, bad_strs) == NULL);
	assert(bd__msg__unpack(NULL, sizeof bad_oneof, bad_oneof) == NULL);

	m = bd__msg__unpack(NULL, sizeof bad_blob, bad_blob);
	assert(m != NULL && m->blob.len == 2);
	bd__msg__free_unpacked(m, NULL);
	m = bd__msg__unpack(NULL, sizeof bad_inner, bad_inner);
	assert(m != NULL && m->inner.len == 2);
	bd__msg__free_unpacked(m, NULL);

	/* protobuf_c_message_validate_utf8 checks the memory, too */
	unchecked.str = bd("fine");
	assert(protobuf_c_message_validate_utf8(&unchecked.base, &bad));
	unchecked.str.len = 2;
	unchecked.str.data = (uint8_t *) "\xc3\x28";
	assert(!protobuf_c_message_validate_utf8(&unchecked.base, &bad));
	assert(bad != NULL && strcmp(bad->name, "str") == 0);
	unchecked.str = bd("");
	{
		ProtobufCBinaryData strs[2] = { bd("ok"), { 1, (uint8_t *) "\xff" } };

		unchecked.n_strs = 2;
		unchecked.strs = strs;
		assert(!protobuf_c_message_validate_utf8(&unchecked.base, &bad));
		assert(strcmp(bad->name, "strs") == 0);
		unchecked.n_strs = 1;
		assert(protobuf_c_message_validate_utf8(&unchecked.base, &bad));
	}
}

static void
test_proto2(void)
{
	Bd2__Msg m = BD2__MSG__INIT;
	Bd2__Msg *back;
	uint8_t wire[] = { 0x12, 3, 'a', 'b', 'c' };	/* r = "abc"; d is absent */

	/* the default of a string, as binary data */
	assert(m.d.len == 2 && memcmp(m.d.data, "hi", 2) == 0);
	back = bd2__msg__unpack(NULL, sizeof wire, wire);
	assert(back != NULL);
	assert(back->d.len == 2 && memcmp(back->d.data, "hi", 2) == 0);
	assert(!back->has_d);
	assert(back->r.len == 3 && memcmp(back->r.data, "abc", 3) == 0);
	bd2__msg__free_unpacked(back, NULL);

	/* a set optional one is written, an unset one is not */
	m.r = bd("x");
	assert(bd2__msg__get_packed_size(&m) == 3);
	m.has_d = 1;
	m.d = bd("yo");
	assert(bd2__msg__get_packed_size(&m) == 3 + 4);
}

/* gen_default_instance = false (file option), true again for one message */
static void
test_no_default_instance(void)
{
	Nodi__A a, *back;
	Nodi__A__Nested n;
	Nodi__B b;
	uint8_t empty[1];

	assert(nodi__a__descriptor.default_instance == NULL);
	assert(nodi__a__nested__descriptor.default_instance == NULL);	/* inherited */
	assert(nodi__b__descriptor.default_instance != NULL);	/* overridden */

	/* initialization still works, through the init functions */
	protobuf_c_message_init(&nodi__a__descriptor, &a);
	assert(a.x == 7 && strcmp(a.s, "hi") == 0);
	nodi__a__nested__init(&n);
	assert(n.y == 9);
	protobuf_c_message_init(&nodi__b__descriptor, &b);
	assert(b.x == 5);
	back = nodi__a__unpack(NULL, 0, empty);
	assert(back != NULL && back->x == 7 && strcmp(back->s, "hi") == 0);
	nodi__a__free_unpacked(back, NULL);
}

int
main(void)
{
	test_no_default_instance();
	test_descriptors();
	test_wire_and_roundtrip();
	test_empty_and_merge();
	test_binary_messages();
	test_utf8();
	test_proto2();
	printf("ok\n");
	return 0;
}
