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
		/* the first byte is not checked: an empty list is not valid C */ \
		static const uint8_t want[] = { 0, __VA_ARGS__ }; \
		uint8_t buf[256]; \
		size_t n = size_fn(msg); \
		assert(n <= sizeof(buf)); \
		assert(pack_fn(msg, buf) == n); \
		check_bytes(what, buf, n, want + 1, sizeof(want) - 1); \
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
/* what the descriptors say about the features of a message and its fields */
static void
test_features(void)
{
	const ProtobufCMessageDescriptor *md = &editions__msg__descriptor;
	const ProtobufCMessageDescriptor *id = &editions__implicit__descriptor;
	const ProtobufCFeatures *f = md->features;

	/* edition 2023 defaults */
	assert(f != NULL && sizeof(*f) == 12);
	/* the shared instance, not one of the file's own */
	assert(f == &protobuf_c_features_edition_2023);
	assert(f->field_presence == PROTOBUF_C_FIELD_PRESENCE_EXPLICIT);
	assert(f->utf8_validation == PROTOBUF_C_UTF8_VALIDATION_VERIFY);
	assert(f->enum_type == PROTOBUF_C_ENUM_TYPE_OPEN);
	assert(f->message_encoding == PROTOBUF_C_MESSAGE_ENCODING_LENGTH_PREFIXED);
	assert(editions__color__descriptor.features != NULL);
	assert(editions__color__descriptor.features->enum_type == PROTOBUF_C_ENUM_TYPE_OPEN);

	/* presence and encoding are told by the label and the flag, not by
	 * a field descriptor extension */
	assert(field(md, "explicit_int")->label == PROTOBUF_C_LABEL_OPTIONAL);
	assert(field(md, "implicit_int")->label == PROTOBUF_C_LABEL_NONE);
	assert(field(md, "required_int")->label == PROTOBUF_C_LABEL_REQUIRED);
	assert(field(md, "packed_ints")->flags & PROTOBUF_C_FIELD_FLAG_PACKED);
	assert(!(field(md, "expanded_ints")->flags & PROTOBUF_C_FIELD_FLAG_PACKED));
	assert(field(md, "explicit_int")->json_name == NULL && field(md, "explicit_int")->features == NULL);
	assert(field(md, "implicit_int")->json_name == NULL && field(md, "implicit_int")->features == NULL);
	assert(field(md, "packed_ints")->json_name == NULL && field(md, "packed_ints")->features == NULL);

	/* a feature that a field overrides, and that is not told otherwise */
	f = field(md, "lax_str")->features;
	assert(f != NULL && f->utf8_validation == PROTOBUF_C_UTF8_VALIDATION_NONE);
	assert(field(md, "lax_str")->json_name == NULL);

	/* file-level options apply to every message */
	assert(id->features->field_presence == PROTOBUF_C_FIELD_PRESENCE_IMPLICIT);
	assert(field(id, "a")->label == PROTOBUF_C_LABEL_NONE);
	assert(field(id, "f")->label == PROTOBUF_C_LABEL_OPTIONAL);
}

/* the json_name of a field is recorded only when it is not the default */
static void
test_json_name(void)
{
	const ProtobufCMessageDescriptor *nd = &editions__names__descriptor;

	assert(field(nd, "plain")->json_name == NULL);
	assert(field(nd, "snake_case_name")->json_name == NULL);	/* snakeCaseName */
	assert(strcmp(field(nd, "renamed")->json_name, "customName") == 0);
	assert(field(nd, "renamed")->features == NULL);
	assert(field(nd, "tally")->json_name == NULL);
}

int
main(void)
{
	test_features();
	test_json_name();
	test_explicit_presence();
	test_implicit_presence();
	test_repeated_encoding();
	test_file_level_features();
	test_roundtrip();
	puts("editions: ok");
	return 0;
}
