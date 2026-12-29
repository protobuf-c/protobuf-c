#include <assert.h>
#include <stdint.h>
#include <stdlib.h>

#include "t/bool-wire-type/bool-wire-type.pb-c.h"

/*
 * A bool field is a varint on the wire.  Encodings that carry the
 * field with any other wire type must be rejected, like they are
 * for the other scalar types.  In particular, a length-delimited
 * encoding must not be accepted: parse_boolean() would otherwise
 * scan the length prefix as part of the value, so a zero payload
 * byte would still unpack as true.
 */
int main(void)
{
	/* Valid varint encodings. */
	{
		const uint8_t data[] = {0x08, 0x01};
		BoolWire *m = bool_wire__unpack(NULL, sizeof(data), data);
		assert(m != NULL);
		assert(m->has_flag);
		assert(m->flag);
		bool_wire__free_unpacked(m, NULL);
	}
	{
		const uint8_t data[] = {0x08, 0x00};
		BoolWire *m = bool_wire__unpack(NULL, sizeof(data), data);
		assert(m != NULL);
		assert(m->has_flag);
		assert(!m->flag);
		bool_wire__free_unpacked(m, NULL);
	}

	/* Wrong wire types for a singular bool field. */
	{
		/* length-delimited, payload is a single zero byte */
		const uint8_t data[] = {0x0a, 0x01, 0x00};
		assert(bool_wire__unpack(NULL, sizeof(data), data) == NULL);
	}
	{
		/* length-delimited, empty payload */
		const uint8_t data[] = {0x0a, 0x00};
		assert(bool_wire__unpack(NULL, sizeof(data), data) == NULL);
	}
	{
		/* 32-bit */
		const uint8_t data[] = {0x0d, 0x01, 0x00, 0x00, 0x00};
		assert(bool_wire__unpack(NULL, sizeof(data), data) == NULL);
	}
	{
		/* 64-bit */
		const uint8_t data[] = {0x09, 0x01, 0x00, 0x00, 0x00,
					0x00, 0x00, 0x00, 0x00};
		assert(bool_wire__unpack(NULL, sizeof(data), data) == NULL);
	}

	/* Repeated bool: packed and unpacked varint elements stay valid. */
	{
		const uint8_t data[] = {0x12, 0x02, 0x01, 0x00};
		BoolWire *m = bool_wire__unpack(NULL, sizeof(data), data);
		assert(m != NULL);
		assert(m->n_flags == 2);
		assert(m->flags[0]);
		assert(!m->flags[1]);
		bool_wire__free_unpacked(m, NULL);
	}
	{
		const uint8_t data[] = {0x10, 0x01, 0x10, 0x00};
		BoolWire *m = bool_wire__unpack(NULL, sizeof(data), data);
		assert(m != NULL);
		assert(m->n_flags == 2);
		assert(m->flags[0]);
		assert(!m->flags[1]);
		bool_wire__free_unpacked(m, NULL);
	}
	{
		/* A repeated element with a 32-bit wire type is rejected. */
		const uint8_t data[] = {0x15, 0x01, 0x00, 0x00, 0x00};
		assert(bool_wire__unpack(NULL, sizeof(data), data) == NULL);
	}

	return EXIT_SUCCESS;
}
