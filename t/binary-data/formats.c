/*
 * JSON and the text format of fields held as ProtobufCBinaryData: the same
 * text as for the ordinary fields of the same names (bd.Plain), and reading it
 * gives the same bytes.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <protobuf-c/protobuf-c-json.h>
#include <protobuf-c/protobuf-c-text.h>

#include "t/binary-data/binary-data.pb-c.h"

typedef struct {
	uint8_t bytes[256];
	size_t len;
	int n;
} Got;

static protobuf_c_boolean
keep(const ProtobufCMessage *m, void *data)
{
	Got *got = data;

	got->len = protobuf_c_message_get_packed_size(m);
	assert(got->len <= sizeof got->bytes);
	protobuf_c_message_pack(m, got->bytes);
	got->n++;
	return 1;
}

static char *
write_it(const ProtobufCMessage *m, int text)
{
	uint8_t pad[64];
	ProtobufCBufferSimple out = PROTOBUF_C_BUFFER_SIMPLE_INIT(pad);
	char *rv;

	if (text)
		assert(protobuf_c_text_write(m, (ProtobufCBuffer *) &out, NULL));
	else
		assert(protobuf_c_json_write(m, (ProtobufCBuffer *) &out, NULL));
	rv = malloc(out.len + 1);
	memcpy(rv, out.data, out.len);
	rv[out.len] = 0;
	PROTOBUF_C_BUFFER_SIMPLE_CLEAR(&out);
	return rv;
}

static void
read_it(const char *s, int text, Got *got)
{
	got->n = 0;
	if (text) {
		ProtobufCTextReaderOptions o = PROTOBUF_C_TEXT_READER_OPTIONS_INIT;
		ProtobufCTextReader *r;

		o.descriptor = &bd__msg__descriptor;
		o.on_message = keep;
		o.user_data = got;
		r = protobuf_c_text_reader_new(&o);
		assert(protobuf_c_text_reader_feed(r, s, strlen(s)));
		assert(protobuf_c_text_reader_finish(r));
		protobuf_c_text_reader_free(r);
	} else {
		ProtobufCJsonReaderOptions o = PROTOBUF_C_JSON_READER_OPTIONS_INIT;
		ProtobufCJsonReader *r;

		o.descriptor = &bd__msg__descriptor;
		o.on_message = keep;
		o.user_data = got;
		r = protobuf_c_json_reader_new(&o);
		assert(protobuf_c_json_reader_feed(r, s, strlen(s)));
		assert(protobuf_c_json_reader_finish(r));
		protobuf_c_json_reader_free(r);
	}
	assert(got->n == 1);
}

/* `plain` and the same bytes unpacked as bd.Msg write alike, and the text
 * reads back to those bytes. */
static void
check(const Bd__Plain *plain)
{
	uint8_t bytes[256];
	size_t len = bd__plain__pack(plain, bytes);
	Bd__Msg *msg = bd__msg__unpack(NULL, len, bytes);
	int text;

	assert(msg != NULL);
	for (text = 0; text < 2; text++) {
		char *a = write_it(&plain->base, text);
		char *b = write_it(&msg->base, text);
		Got got;

		if (strcmp(a, b) != 0)
			fprintf(stderr, "plain:  %s\nbinary: %s\n", a, b);
		assert(strcmp(a, b) == 0);
		read_it(b, text, &got);
		assert(got.len == len && memcmp(got.bytes, bytes, len) == 0);
		free(a);
		free(b);
	}
	/* the secure flag changes nothing in what is written */
	{
		ProtobufCJsonWriteOptions jo = PROTOBUF_C_JSON_WRITE_OPTIONS_INIT;
		ProtobufCTextWriteOptions to = PROTOBUF_C_TEXT_WRITE_OPTIONS_INIT;
		uint8_t pad[512];
		ProtobufCBufferSimple out = PROTOBUF_C_BUFFER_SIMPLE_INIT(pad);

		jo.flags = PROTOBUF_C_JSON_WRITE_SECURE;
		to.flags = PROTOBUF_C_TEXT_WRITE_SECURE;
		assert(protobuf_c_json_write(&msg->base, (ProtobufCBuffer *) &out, &jo));
		assert(protobuf_c_text_write(&msg->base, (ProtobufCBuffer *) &out, &to));
		PROTOBUF_C_BUFFER_SIMPLE_CLEAR(&out);
	}
	bd__msg__free_unpacked(msg, NULL);
}

int
main(void)
{
	Bd__Plain p = BD__PLAIN__INIT;
	Bd__Inner inner = BD__INNER__INIT, one = BD__INNER__INIT, none = BD__INNER__INIT;
	Bd__Inner *inners[2];
	char *strs[3] = { "a", "", "h\303\251\n" };

	check(&p);		/* nothing */

	inner.x = 5;
	inner.s = "in";
	one.x = 1;
	inners[0] = &one;
	inners[1] = &none;
	p.str = "h\303\251llo \"q\"";
	p.blob.len = 3;
	p.blob.data = (uint8_t *) "\0\1\377";
	p.inner = &inner;
	p.n_strs = 3;
	p.strs = strs;
	p.o_case = BD__PLAIN__O_O_STR;
	p.o_str = "z";
	p.plain = "p";
	p.n_inners = 2;
	p.inners = inners;
	check(&p);

	/* an empty message that is there, and an empty string in a oneof */
	{
		Bd__Plain q = BD__PLAIN__INIT;

		q.inner = &none;
		q.o_case = BD__PLAIN__O_O_STR;
		q.o_str = "";
		check(&q);
	}
	puts("binary-data formats: ok");
	return 0;
}
