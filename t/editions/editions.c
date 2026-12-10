/*
 * Tests for code generated from "edition = 2023" .proto files: the edition
 * features (field_presence, repeated_field_encoding) must select the same
 * wire behavior that proto2 and proto3 files get.
 */

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "t/editions/editions.pb-c.h"
#include "t/editions/editions-implicit.pb-c.h"
#include "t/editions/utf8-proto2.pb-c.h"
#include "t/editions/utf8-proto3.pb-c.h"
#include "t/editions/enums.pb-c.h"
#include "t/editions/enums-proto2.pb-c.h"
#include <protobuf-c/protobuf-c-message-unpack.h>

static void
check_bytes(const char *what, const uint8_t *got, size_t got_len,
	    const uint8_t *want, size_t want_len)
{
	if (got_len != want_len || memcmp(got, want, want_len) != 0) {
		size_t i;
		fprintf(stderr, "%s: wire mismatch\n  got: ", what);
		for (i = 0; i < got_len; i++)
			fprintf(stderr, "%02x ", got[i]);
		fprintf(stderr, "\n  want:");
		for (i = 0; i < want_len; i++)
			fprintf(stderr, " %02x", want[i]);
		fprintf(stderr, "\n");
		assert(0);
	}
}

#define CHECK_PACKED(what, msg, pack_fn, size_fn, ...) \
	do { \
		static const uint8_t want[] = { __VA_ARGS__ }; \
		uint8_t buf[256]; \
		size_t n = size_fn(msg); \
		assert(n <= sizeof(buf)); \
		assert(pack_fn(msg, buf) == n); \
		check_bytes(what, buf, n, want, sizeof(want)); \
	} while (0)

#define CHECK_MSG(what, msg, ...) \
	CHECK_PACKED(what, msg, editions__msg__pack, editions__msg__get_packed_size, __VA_ARGS__)
#define CHECK_IMPLICIT(what, msg, ...) \
	CHECK_PACKED(what, msg, editions__implicit__pack, editions__implicit__get_packed_size, __VA_ARGS__)

static void
test_explicit_presence(void)
{
	Editions__Msg m = EDITIONS__MSG__INIT;

	/* Defaults: only the legacy-required field is serialized. */
	assert(m.with_default == 42);
	CHECK_MSG("defaults", &m, 0x58, 0x00);

	/* Explicit presence: a zero that is present is sent. */
	m.has_explicit_int = 1;
	m.explicit_int = 0;
	CHECK_MSG("explicit zero", &m, 0x08, 0x00, 0x58, 0x00);

	/* Explicit-presence strings and bytes use NULL for "not present". */
	assert(m.explicit_str == NULL);
	m.explicit_str = (char *) "";
	CHECK_MSG("empty explicit string", &m, 0x08, 0x00, 0x12, 0x00, 0x58, 0x00);
}

static void
test_implicit_presence(void)
{
	Editions__Msg m = EDITIONS__MSG__INIT;

	/* Implicit presence: zero/empty values are never sent... */
	assert(m.implicit_str != NULL && m.implicit_str[0] == 0);
	CHECK_MSG("implicit zero", &m, 0x58, 0x00);

	/* ...but non-zero values are. */
	m.implicit_int = 5;
	CHECK_MSG("implicit nonzero", &m, 0x38, 0x05, 0x58, 0x00);
}

static void
test_repeated_encoding(void)
{
	Editions__Msg m = EDITIONS__MSG__INIT;
	int32_t v[2] = { 1, 2 };

	/* Edition 2023 default: PACKED. */
	m.n_packed_ints = 2;
	m.packed_ints = v;
	CHECK_MSG("packed", &m, 0x2a, 0x02, 0x01, 0x02, 0x58, 0x00);
	m.n_packed_ints = 0;
	m.packed_ints = NULL;

	/* features.repeated_field_encoding = EXPANDED. */
	m.n_expanded_ints = 2;
	m.expanded_ints = v;
	CHECK_MSG("expanded", &m, 0x30, 0x01, 0x30, 0x02, 0x58, 0x00);
}

static void
test_file_level_features(void)
{
	Editions__Implicit m = EDITIONS__IMPLICIT__INIT;
	int64_t v = 1;

	/* File-level IMPLICIT: nothing present, nothing sent. */
	CHECK_IMPLICIT("file implicit defaults", &m);

	/* A field may opt back in to explicit presence. */
	m.has_f = 1;
	CHECK_IMPLICIT("field explicit override", &m, 0x30, 0x00);
	m.has_f = 0;

	m.n_d = 1;
	m.d = &v;
	CHECK_IMPLICIT("packed repeated", &m, 0x22, 0x01, 0x01);
	m.n_d = 0;
	m.n_e = 1;
	m.e = &v;
	CHECK_IMPLICIT("expanded repeated", &m, 0x28, 0x01);
}

static void
test_roundtrip(void)
{
	Editions__Msg m = EDITIONS__MSG__INIT;
	Editions__Msg *u;
	int32_t v[2] = { 7, 8 };
	uint8_t buf[256];
	size_t n;

	m.has_explicit_int = 1;
	m.explicit_int = 0;
	m.implicit_int = 9;
	m.required_int = 3;
	m.n_packed_ints = 2;
	m.packed_ints = v;
	m.n_expanded_ints = 2;
	m.expanded_ints = v;
	m.choice_case = EDITIONS__MSG__CHOICE_CHOICE_INT;
	m.choice_int = 11;

	n = editions__msg__pack(&m, buf);
	u = editions__msg__unpack(NULL, n, buf);
	assert(u != NULL);
	assert(u->has_explicit_int && u->explicit_int == 0);
	assert(!u->has_explicit_bytes);
	assert(u->implicit_int == 9);
	assert(u->required_int == 3);
	assert(u->n_packed_ints == 2 && u->packed_ints[1] == 8);
	assert(u->n_expanded_ints == 2 && u->expanded_ints[0] == 7);
	assert(u->choice_case == EDITIONS__MSG__CHOICE_CHOICE_INT);
	assert(u->choice_int == 11);
	editions__msg__free_unpacked(u, NULL);
}

static const ProtobufCFieldDescriptor *
field(const ProtobufCMessageDescriptor *d, const char *name)
{
	const ProtobufCFieldDescriptor *f =
		protobuf_c_message_descriptor_get_field_by_name(d, name);
	assert(f != NULL);
	return f;
}

/* The resolved features are recorded in the descriptors. */
static void
test_features(void)
{
	const ProtobufCMessageDescriptor *md = &editions__msg__descriptor;
	const ProtobufCMessageDescriptor *id = &editions__implicit__descriptor;
	const ProtobufCFeatures *f;

	f = field(md, "explicit_int")->features;
	assert(f != NULL && f->struct_size >= sizeof(*f));
	assert(f->field_presence == PROTOBUF_C_FIELD_PRESENCE_EXPLICIT);
	assert(f->utf8_validation == PROTOBUF_C_UTF8_VALIDATION_VERIFY);
	assert(f->enum_type == PROTOBUF_C_ENUM_TYPE_OPEN);
	assert(f->message_encoding == PROTOBUF_C_MESSAGE_ENCODING_LENGTH_PREFIXED);

	f = field(md, "implicit_int")->features;
	assert(f->field_presence == PROTOBUF_C_FIELD_PRESENCE_IMPLICIT);

	f = field(md, "required_int")->features;
	assert(f->field_presence == PROTOBUF_C_FIELD_PRESENCE_LEGACY_REQUIRED);

	f = field(md, "packed_ints")->features;
	assert(f->repeated_field_encoding == PROTOBUF_C_REPEATED_FIELD_ENCODING_PACKED);
	f = field(md, "expanded_ints")->features;
	assert(f->repeated_field_encoding == PROTOBUF_C_REPEATED_FIELD_ENCODING_EXPANDED);

	/* Identical features share one object. */
	assert(field(md, "explicit_int")->features == field(md, "explicit_str")->features);
	assert(md->features != NULL);

	assert(editions__color__descriptor.features != NULL);
	assert(editions__color__descriptor.features->enum_type == PROTOBUF_C_ENUM_TYPE_OPEN);

	/* File-level options apply to every member; fields may override. */
	assert(field(id, "a")->features->field_presence == PROTOBUF_C_FIELD_PRESENCE_IMPLICIT);
	assert(field(id, "f")->features->field_presence == PROTOBUF_C_FIELD_PRESENCE_EXPLICIT);
}

/* ---- UTF-8 validation of string fields on unpack ---- */

static int warn_calls;
static protobuf_c_boolean
warn_validator(size_t len, const char *data)
{
	if (!protobuf_c_validate_utf8_strict(len, data))
		warn_calls++;	/* the example would print a warning */
	return 1;
}

static int custom_calls;
static protobuf_c_boolean
custom_validator(size_t len, const char *data)
{
	(void) len; (void) data;
	custom_calls++;
	return 0;	/* rejects everything */
}

static void
test_utf8_validator(void)
{
	/* well-formed */
	assert(protobuf_c_validate_utf8_strict(0, ""));
	assert(protobuf_c_validate_utf8_strict(5, "plain"));
	assert(protobuf_c_validate_utf8_strict(2, "\xc3\xa9"));		/* U+00E9 */
	assert(protobuf_c_validate_utf8_strict(3, "\xe2\x82\xac"));	/* U+20AC */
	assert(protobuf_c_validate_utf8_strict(4, "\xf0\x9f\x98\x80"));	/* U+1F600 */
	assert(protobuf_c_validate_utf8_strict(3, "a\0b"));		/* NUL is fine */
	assert(protobuf_c_validate_utf8_strict(3, "\xed\x9f\xbf"));	/* U+D7FF */
	assert(protobuf_c_validate_utf8_strict(4, "\xf4\x8f\xbf\xbf"));	/* U+10FFFF */
	/* malformed */
	assert(!protobuf_c_validate_utf8_strict(1, "\xff"));
	assert(!protobuf_c_validate_utf8_strict(1, "\x80"));		/* stray continuation */
	assert(!protobuf_c_validate_utf8_strict(1, "\xc3"));		/* truncated */
	assert(!protobuf_c_validate_utf8_strict(2, "\xc0\x80"));	/* overlong NUL */
	assert(!protobuf_c_validate_utf8_strict(3, "\xe0\x80\x80"));	/* overlong */
	assert(!protobuf_c_validate_utf8_strict(3, "\xed\xa0\x80"));	/* surrogate */
	assert(!protobuf_c_validate_utf8_strict(4, "\xf4\x90\x80\x80"));	/* > U+10FFFF */
	assert(!protobuf_c_validate_utf8_strict(4, "\xf0\x80\x80\x80"));	/* overlong */
	assert(!protobuf_c_validate_utf8_strict(2, "a\xc3"));
}

/* Unpack `wire` as `desc`; returns the message or NULL. */
static ProtobufCMessage *
unpack(const ProtobufCMessageDescriptor *desc, const char *wire, size_t len)
{
	return protobuf_c_message_unpack(desc, NULL, len, (const uint8_t *) wire);
}

static void
test_utf8(void)
{
	/* field 1 (len 2): ff fe, which is not UTF-8 */
	static const char bad1[] = "\x0a\x02\xff\xfe";
	static const char good1[] = "\x0a\x02\xc3\xa9";
	/* field 2 (repeated string) with a bad second element */
	static const char bad_rep[] = "\x12\x01" "a" "\x12\x01\xff";
	/* field 3 (oneof string) */
	static const char bad_oneof[] = "\x1a\x01\xff";
	/* field 5 (map<string,string>): entry { key: 0xff } */
	static const char bad_map[] = "\x2a\x03\x0a\x01\xff";
	/* field 6 (bytes) may hold anything */
	static const char raw[] = "\x32\x02\xff\xfe";
	ProtobufCMessage *m;

	assert(protobuf_c_validate_utf8 == protobuf_c_validate_utf8_strict);

	/* proto3: verified */
	m = unpack(&editions__utf8_proto3__descriptor, good1, 4);
	assert(m != NULL);
	protobuf_c_message_free_unpacked(m, NULL);
	assert(unpack(&editions__utf8_proto3__descriptor, bad1, 4) == NULL);
	assert(unpack(&editions__utf8_proto3__descriptor, bad_rep, 6) == NULL);
	assert(unpack(&editions__utf8_proto3__descriptor, bad_oneof, 3) == NULL);
	assert(unpack(&editions__utf8_proto3__descriptor, bad_map, 5) == NULL);
	m = unpack(&editions__utf8_proto3__descriptor, raw, 4);	/* bytes */
	assert(m != NULL);
	protobuf_c_message_free_unpacked(m, NULL);

	/* proto2: not verified */
	m = unpack(&editions__utf8_proto2__descriptor, bad1, 4);
	assert(m != NULL);
	protobuf_c_message_free_unpacked(m, NULL);

	/* edition 2023: verified by default, unless the field opts out */
	{
		/* Msg has a required field 11, so every wire string has it */
		static const char ok_explicit[] = "\x58\x01\x12\x01" "a";
		static const char bad_explicit[] = "\x58\x01\x12\x01\xff";	/* field 2 */
		static const char bad_lax[] = "\x58\x01\x7a\x01\xff";	/* field 15 */

		m = unpack(&editions__msg__descriptor, ok_explicit, 5);
		assert(m != NULL);
		protobuf_c_message_free_unpacked(m, NULL);
		assert(unpack(&editions__msg__descriptor, bad_explicit, 5) == NULL);
		m = unpack(&editions__msg__descriptor, bad_lax, 5);
		assert(m != NULL);
		protobuf_c_message_free_unpacked(m, NULL);
	}

	/* the escape hatch: a validator that warns and accepts (the example in
	 * protobuf-c.h) */
	protobuf_c_validate_utf8 = warn_validator;
	m = unpack(&editions__utf8_proto3__descriptor, bad1, 4);
	assert(m != NULL && warn_calls == 1);
	protobuf_c_message_free_unpacked(m, NULL);
	m = unpack(&editions__utf8_proto3__descriptor, good1, 4);
	assert(m != NULL && warn_calls == 1);	/* silent when it is valid */
	protobuf_c_message_free_unpacked(m, NULL);

	/* ... or one that rejects everything */
	protobuf_c_validate_utf8 = custom_validator;
	assert(unpack(&editions__utf8_proto3__descriptor, good1, 4) == NULL);
	assert(custom_calls == 1);
	m = unpack(&editions__utf8_proto2__descriptor, good1, 4);	/* not asked */
	assert(m != NULL && custom_calls == 1);
	protobuf_c_message_free_unpacked(m, NULL);

	protobuf_c_validate_utf8 = protobuf_c_validate_utf8_strict;
	puts("utf8 validation ok");
}

/* ---- protobuf_c_message_validate_utf8() ---- */

static const ProtobufCFieldDescriptor *
named_field(const ProtobufCMessageDescriptor *d, const char *name)
{
	unsigned i;
	for (i = 0; i < d->n_fields; i++)
		if (strcmp(d->fields[i].name, name) == 0)
			return &d->fields[i];
	assert(0);
	return NULL;
}

static void
test_validate_message(void)
{
	const ProtobufCMessageDescriptor *d = &editions__utf8_proto3__descriptor;
	const ProtobufCFieldDescriptor *bad = (void *) 1;
	Editions__Utf8Proto3 m = EDITIONS__UTF8_PROTO3__INIT;
	Editions__Utf8Proto3 child = EDITIONS__UTF8_PROTO3__INIT;
	Editions__Utf8Proto3 *children[1];
	char *strs[2];
	Editions__Utf8Proto3__MEntry entry = EDITIONS__UTF8_PROTO3__MENTRY__INIT;
	Editions__Utf8Proto3__MEntry *entries[1];
	Editions__Msg msg = EDITIONS__MSG__INIT;
	Editions__Utf8Proto2 p2 = EDITIONS__UTF8_PROTO2__INIT;

	/* valid, and empty */
	assert(protobuf_c_message_validate_utf8(&m.base, &bad) && bad == NULL);
	m.s = "caf\xc3\xa9";
	assert(protobuf_c_message_validate_utf8(&m.base, NULL));

	/* singular */
	m.s = "\xff";
	assert(!protobuf_c_message_validate_utf8(&m.base, &bad));
	assert(bad == named_field(d, "s"));
	assert(!protobuf_c_message_validate_utf8(&m.base, NULL));
	m.s = NULL;

	/* repeated */
	strs[0] = "ok";
	strs[1] = "\xc3";
	m.n_rs = 2;
	m.rs = strs;
	assert(!protobuf_c_message_validate_utf8(&m.base, &bad));
	assert(bad == named_field(d, "rs"));
	m.n_rs = 1;				/* only the valid one counts */
	assert(protobuf_c_message_validate_utf8(&m.base, &bad) && bad == NULL);
	m.n_rs = 0;
	m.rs = NULL;

	/* oneof: only the selected member is looked at */
	m.os = "\xff";
	m.choice_case = EDITIONS__UTF8_PROTO3__CHOICE_OI;
	assert(protobuf_c_message_validate_utf8(&m.base, NULL));
	m.choice_case = EDITIONS__UTF8_PROTO3__CHOICE_OS;
	assert(!protobuf_c_message_validate_utf8(&m.base, &bad));
	assert(bad == named_field(d, "os"));
	m.choice_case = EDITIONS__UTF8_PROTO3__CHOICE__NOT_SET;
	m.os = NULL;

	/* map entries are repeated messages */
	entry.key = "\xfe";
	entry.value = "v";
	entries[0] = &entry;
	m.n_m = 1;
	m.m = entries;
	assert(!protobuf_c_message_validate_utf8(&m.base, &bad));
	assert(bad == named_field(&editions__utf8_proto3__mentry__descriptor, "key"));
	m.n_m = 0;
	m.m = NULL;

	/* bytes are never checked */
	m.raw.data = (uint8_t *) "\xff\xfe";
	m.raw.len = 2;
	assert(protobuf_c_message_validate_utf8(&m.base, NULL));

	/* sub-messages, singular and repeated */
	child.s = "\xff";
	m.child = &child;
	assert(!protobuf_c_message_validate_utf8(&m.base, &bad));
	assert(bad == named_field(d, "s"));	/* the innermost field */
	m.child = NULL;
	children[0] = &child;
	m.n_children = 1;
	m.children = children;
	assert(!protobuf_c_message_validate_utf8(&m.base, NULL));
	child.s = "fine";
	assert(protobuf_c_message_validate_utf8(&m.base, NULL));

	/* proto2: not checked; edition 2023: checked, with a per-field opt-out */
	p2.s = "\xff";
	assert(protobuf_c_message_validate_utf8(&p2.base, NULL));
	msg.required_int = 1;
	msg.explicit_str = "\xff";
	assert(!protobuf_c_message_validate_utf8(&msg.base, &bad));
	assert(bad == named_field(&editions__msg__descriptor, "explicit_str"));
	msg.explicit_str = NULL;
	msg.lax_str = "\xff";
	assert(protobuf_c_message_validate_utf8(&msg.base, NULL));

	/* it uses protobuf_c_validate_utf8, so the replacement policy applies */
	m.s = "\xff";
	protobuf_c_validate_utf8 = warn_validator;
	assert(protobuf_c_message_validate_utf8(&m.base, NULL));
	protobuf_c_validate_utf8 = protobuf_c_validate_utf8_strict;
	puts("validate_utf8 ok");
}

/* ---- closed and open enums ---- */

static Editions__Enums *
unpack_enums(const uint8_t *data, size_t len)
{
	return editions__enums__unpack(NULL, len, data);
}

static void
test_closed_enums(void)
{
	/* closed = 7 (undefined), req = 1 */
	static const uint8_t unknown_single[] = { 0x08, 0x07, 0x30, 0x01 };
	static const uint8_t known_single[] = { 0x08, 0x05, 0x30, 0x01 };
	static const uint8_t open_single[] = { 0x10, 0x07, 0x30, 0x01 };
	/* rep = packed [1, 7, 5, 9], req = 1 */
	static const uint8_t packed[] = { 0x1a, 0x04, 0x01, 0x07, 0x05, 0x09,
					  0x30, 0x01 };
	/* rep_expanded = 1, 8 and packed [1, 8] (both encodings accepted) */
	static const uint8_t expanded[] = { 0x20, 0x01, 0x20, 0x08,
					    0x22, 0x02, 0x01, 0x08, 0x30, 0x01 };
	/* closed_choice = 7, req = 1 */
	static const uint8_t oneof_unknown[] = { 0x28, 0x07, 0x30, 0x01 };
	/* req = 9 (undefined): the required field is missing */
	static const uint8_t req_unknown[] = { 0x30, 0x09 };
	Editions__Enums *m;
	uint8_t buf[64];
	size_t n;

	/* An undefined value of a closed enum becomes an unknown field. */
	m = unpack_enums(unknown_single, sizeof(unknown_single));
	assert(m != NULL);
	assert(m->has_closed == 0 && m->closed == EDITIONS__CLOSED_E__CLOSED_A);
	assert(m->base.n_unknown_fields == 1);
	assert(m->base.unknown_fields[0].tag == 1);
	assert(m->base.unknown_fields[0].wire_type == PROTOBUF_C_WIRE_TYPE_VARINT);
	/* ... and is written back unchanged. */
	n = editions__enums__pack(m, buf);
	assert(n == 4);
	editions__enums__free_unpacked(m, NULL);

	m = unpack_enums(known_single, sizeof(known_single));
	assert(m != NULL);
	assert(m->has_closed && m->closed == EDITIONS__CLOSED_E__CLOSED_C);
	assert(m->base.n_unknown_fields == 0);
	editions__enums__free_unpacked(m, NULL);

	/* Open enums keep any value. */
	m = unpack_enums(open_single, sizeof(open_single));
	assert(m != NULL);
	assert(m->has_open && (int) m->open == 7);
	assert(m->base.n_unknown_fields == 0);
	editions__enums__free_unpacked(m, NULL);

	/* Packed: defined elements stay, the others become unknown fields. */
	m = unpack_enums(packed, sizeof(packed));
	assert(m != NULL);
	assert(m->n_rep == 2);
	assert(m->rep[0] == EDITIONS__CLOSED_E__CLOSED_B);
	assert(m->rep[1] == EDITIONS__CLOSED_E__CLOSED_C);
	assert(m->base.n_unknown_fields == 2);
	assert(m->base.unknown_fields[0].tag == 3 && m->base.unknown_fields[0].len == 1
	       && m->base.unknown_fields[0].data[0] == 7);
	assert(m->base.unknown_fields[1].tag == 3 && m->base.unknown_fields[1].data[0] == 9);
	editions__enums__free_unpacked(m, NULL);

	m = unpack_enums(expanded, sizeof(expanded));
	assert(m != NULL);
	assert(m->n_rep_expanded == 2);
	assert(m->rep_expanded[0] == EDITIONS__CLOSED_E__CLOSED_B);
	assert(m->rep_expanded[1] == EDITIONS__CLOSED_E__CLOSED_B);
	assert(m->base.n_unknown_fields == 2);
	editions__enums__free_unpacked(m, NULL);

	m = unpack_enums(oneof_unknown, sizeof(oneof_unknown));
	assert(m != NULL);
	assert(m->o_case == EDITIONS__ENUMS__O__NOT_SET);
	assert(m->base.n_unknown_fields == 1);
	editions__enums__free_unpacked(m, NULL);

	/* An undefined value does not satisfy a required field. */
	assert(unpack_enums(req_unknown, sizeof(req_unknown)) == NULL);
}

static void
test_closed_enums_proto2(void)
{
	static const uint8_t single[] = { 0x08, 0x07 };
	static const uint8_t rep[] = { 0x10, 0x01, 0x10, 0x07, 0x12, 0x02, 0x00, 0x09 };
	Editions__Proto2Enums *m;

	m = editions__proto2_enums__unpack(NULL, sizeof(single), single);
	assert(m != NULL);
	assert(!m->has_e && m->base.n_unknown_fields == 1);
	editions__proto2_enums__free_unpacked(m, NULL);

	m = editions__proto2_enums__unpack(NULL, sizeof(rep), rep);
	assert(m != NULL);
	assert(m->n_r == 2 && m->r[0] == EDITIONS__PROTO2_E__P2_B
	       && m->r[1] == EDITIONS__PROTO2_E__P2_A);
	assert(m->base.n_unknown_fields == 2);
	editions__proto2_enums__free_unpacked(m, NULL);

	/* a packed closed enum whose last varint is cut short is an error,
	 * not an unknown field */
	{
		static const uint8_t cut[] = { 0x12, 0x02, 0x01, 0x80 };
		static const uint8_t cut_first[] = { 0x12, 0x01, 0x80 };

		assert(editions__proto2_enums__unpack(NULL, sizeof(cut), cut) == NULL);
		assert(editions__proto2_enums__unpack(NULL, sizeof(cut_first),
						      cut_first) == NULL);
	}
}

/* A value that a closed enum does not define is an unknown field: the policy
 * for those applies to it, packed or not. */
static void
test_closed_enums_policy(void)
{
	static const uint8_t single[] = { 0x08, 0x07 };
	static const uint8_t known[] = { 0x08, 0x01 };
	static const uint8_t rep[] = { 0x10, 0x01, 0x10, 0x07, 0x12, 0x02, 0x00, 0x09 };
	ProtobufCUnpackOptions options = PROTOBUF_C_UNPACK_OPTIONS_INIT;
	ProtobufCError error;
	Editions__Proto2Enums *m;

	options.unknown_fields_policy = PROTOBUF_C_UNKNOWN_FIELDS_DISCARD;
	m = (Editions__Proto2Enums *) protobuf_c_message_unpack_with_options(
		&editions__proto2_enums__descriptor, &options, sizeof(single), single, NULL);
	assert(m != NULL && !m->has_e && m->base.n_unknown_fields == 0);
	editions__proto2_enums__free_unpacked(m, NULL);
	m = (Editions__Proto2Enums *) protobuf_c_message_unpack_with_options(
		&editions__proto2_enums__descriptor, &options, sizeof(rep), rep, NULL);
	assert(m != NULL && m->n_r == 2 && m->r[0] == EDITIONS__PROTO2_E__P2_B
	       && m->r[1] == EDITIONS__PROTO2_E__P2_A);
	assert(m->base.n_unknown_fields == 0);
	editions__proto2_enums__free_unpacked(m, NULL);

	options.unknown_fields_policy = PROTOBUF_C_UNKNOWN_FIELDS_FAIL;
	assert(protobuf_c_message_unpack_with_options(
		&editions__proto2_enums__descriptor, &options, sizeof(single), single, &error) == NULL);
	assert(error.code == PROTOBUF_C_ERROR_INVALID_ARGUMENT);
	assert(protobuf_c_message_unpack_with_options(
		&editions__proto2_enums__descriptor, &options, sizeof(rep), rep, &error) == NULL);
	assert(error.code == PROTOBUF_C_ERROR_INVALID_ARGUMENT);
	m = (Editions__Proto2Enums *) protobuf_c_message_unpack_with_options(
		&editions__proto2_enums__descriptor, &options, sizeof(known), known, &error);
	assert(m != NULL && m->has_e && m->e == EDITIONS__PROTO2_E__P2_B);
	editions__proto2_enums__free_unpacked(m, NULL);

	/* kept, as without options (and a mismatched wire type is another way to
	 * be unknown) */
	options.unknown_fields_policy = PROTOBUF_C_UNKNOWN_FIELDS_KEEP;
	options.mismatched_as_unknown = 1;
	{
		static const uint8_t wrong[] = { 0x0d, 1, 0, 0, 0 };	/* e as fixed32 */

		m = (Editions__Proto2Enums *) protobuf_c_message_unpack_with_options(
			&editions__proto2_enums__descriptor, &options, sizeof(wrong), wrong, NULL);
		assert(m != NULL && !m->has_e && m->base.n_unknown_fields == 1);
		editions__proto2_enums__free_unpacked(m, NULL);
	}
}

/* The descriptors record the json_name of every field, and mark the fields that are maps. */
static void
test_json_name_and_map(void)
{
	const ProtobufCMessageDescriptor *d = &editions__names__descriptor;
	const ProtobufCFieldDescriptor *f;

	f = protobuf_c_message_descriptor_get_field_by_name(d, "plain");
	assert(f != NULL && f->json_name != NULL && strcmp(f->json_name, "plain") == 0 &&
	       !(f->flags & PROTOBUF_C_FIELD_FLAG_MAP));
	f = protobuf_c_message_descriptor_get_field_by_name(d, "snake_case_name");
	assert(f != NULL && f->json_name != NULL &&
	       strcmp(f->json_name, "snakeCaseName") == 0);
	f = protobuf_c_message_descriptor_get_field_by_name(d, "renamed");
	assert(f != NULL && f->json_name != NULL && strcmp(f->json_name, "customName") == 0);
	f = protobuf_c_message_descriptor_get_field_by_name(d, "tally");
	assert(f != NULL && (f->flags & PROTOBUF_C_FIELD_FLAG_MAP) &&
	       f->label == PROTOBUF_C_LABEL_REPEATED && f->type == PROTOBUF_C_TYPE_MESSAGE);
	f = protobuf_c_message_descriptor_get_field_by_name(d, "children");
	assert(f != NULL && !(f->flags & PROTOBUF_C_FIELD_FLAG_MAP));

	/* the lookup by JSON name finds what it should, and only that */
	f = protobuf_c_message_descriptor_get_field_by_json_name(d, "snakeCaseName", 13);
	assert(f != NULL && strcmp(f->name, "snake_case_name") == 0);
	f = protobuf_c_message_descriptor_get_field_by_json_name(d, "customName", 10);
	assert(f != NULL && strcmp(f->name, "renamed") == 0);
	assert(protobuf_c_message_descriptor_get_field_by_json_name(d, "snakeCaseNam", 12) == NULL);
	assert(protobuf_c_message_descriptor_get_field_by_json_name(d, "snake_case_name", 15) == NULL);
	assert(protobuf_c_message_descriptor_get_field_by_json_name(d, "", 0) == NULL);
}

/* Generated descriptors point at a default instance, which is what init and
 * unpack start from; a descriptor with a default instance needs no message_init. */
static void
test_default_instance(void)
{
	ProtobufCMessageDescriptor d = editions__msg__descriptor;
	Editions__Msg a, b;
	uint8_t buf[2] = { 0x58, 1 };  /* required_int = 1 */
	Editions__Msg *u;

	assert(editions__msg__descriptor.default_instance != NULL);
	assert(((const ProtobufCMessage *) editions__msg__descriptor.default_instance)->descriptor
	       == &editions__msg__descriptor);

	editions__msg__init(&a);
	protobuf_c_message_init(&editions__msg__descriptor, &b);
	assert(memcmp(&a, &b, sizeof a) == 0);
	assert(b.with_default == 42);

	/* the copy of the descriptor without message_init still starts at the defaults */
	d.message_init = NULL;
	memset(&b, 0xff, sizeof b);
	protobuf_c_message_init(&d, &b);
	assert(memcmp(&a, &b, sizeof a) == 0);
	u = (Editions__Msg *) protobuf_c_message_unpack(&d, NULL, sizeof buf, buf);
	assert(u != NULL && u->with_default == 42);
	editions__msg__free_unpacked(u, NULL);
}

int
main(void)
{
	test_features();
	test_explicit_presence();
	test_implicit_presence();
	test_repeated_encoding();
	test_file_level_features();
	test_roundtrip();
	test_utf8_validator();
	test_utf8();
	test_validate_message();
	test_closed_enums();
	test_closed_enums_proto2();
	test_closed_enums_policy();
	test_json_name_and_map();
	test_default_instance();
	puts("editions: ok");
	return 0;
}
