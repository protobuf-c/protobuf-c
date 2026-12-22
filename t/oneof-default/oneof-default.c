/* A selected oneof string is written even when it is the field's default. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "t/oneof-default/oneof-default.pb-c.h"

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

/* The three ways of packing agree on `want`, and it reads back as selected. */
static void
packs_as(const OneofDefault__Choice *m, const void *want, size_t want_len)
{
	uint8_t buf[64];
	Collect c = { { collect }, { 0 }, 0 };
	OneofDefault__Choice *back;

	assert(oneof_default__choice__get_packed_size(m) == want_len);
	assert(oneof_default__choice__pack(m, buf) == want_len);
	assert(memcmp(buf, want, want_len) == 0);
	assert(oneof_default__choice__pack_to_buffer(m, &c.base) == want_len);
	assert(c.len == want_len && memcmp(c.data, want, want_len) == 0);
	back = oneof_default__choice__unpack(NULL, want_len, buf);
	assert(back != NULL);
	if (want_len > 0)
		assert(back->which_case == m->which_case);
	oneof_default__choice__free_unpacked(back, NULL);
}

static const void *
default_of(const char *field)
{
	return protobuf_c_message_descriptor_get_field_by_name(
		&oneof_default__choice__descriptor, field)->default_value;
}

int
main(void)
{
	OneofDefault__Choice m = ONEOF_DEFAULT__CHOICE__INIT;

	/* the descriptor's own default string */
	m.which_case = ONEOF_DEFAULT__CHOICE__WHICH_TEXT;
	m.text = (char *) default_of("text");
	packs_as(&m, "\x0a\x04" "dflt", 6);
	/* an empty string from the library, a common way to say "" */
	m.which_case = ONEOF_DEFAULT__CHOICE__WHICH_PLAIN;
	m.plain = (char *) protobuf_c_empty_string;
	packs_as(&m, "\x12\x00", 2);
	/* NULL is no string at all: nothing is written */
	m.plain = NULL;
	packs_as(&m, "", 0);

	puts("oneof-default: ok");
	return 0;
}
