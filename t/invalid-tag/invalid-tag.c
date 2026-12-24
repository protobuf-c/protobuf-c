#include <assert.h>
#include <stdlib.h>

#include "t/invalid-tag/invalid-tag.pb-c.h"

int main(void)
{
	InvalidTagMessage *msg;

	/*
	 * A multi-byte encoding of field number 0 must be rejected.
	 * The single-byte encoding was already rejected, but
	 * 0x80 0x00 (tag 0, wire type 0) followed by a varint
	 * value used to be accepted as an unknown field, and
	 * then re-packed as the invalid bytes 0x00 0x00.
	 */
	{
		uint8_t buf[] = {0x80, 0x00, 0x00};

		msg = invalid_tag_message__unpack(NULL, sizeof buf, buf);
		assert(msg == NULL);
	}

	/*
	 * Field numbers above the maximum of 536870911
	 * (2^29 - 1) must be rejected.  This encoding has all
	 * 32 tag bits set; decoding it also used to shift a
	 * signed int into overflow (undefined behavior).
	 */
	{
		uint8_t buf[] = {0xf8, 0xff, 0xff, 0xff, 0x7f, 0x00};

		msg = invalid_tag_message__unpack(NULL, sizeof buf, buf);
		assert(msg == NULL);
	}

	/* The first field number above the maximum, 536870912. */
	{
		uint8_t buf[] = {0x80, 0x80, 0x80, 0x80, 0x10, 0x00};

		msg = invalid_tag_message__unpack(NULL, sizeof buf, buf);
		assert(msg == NULL);
	}

	/* The maximum valid field number, 536870911, still works. */
	{
		uint8_t buf[] = {0xf8, 0xff, 0xff, 0xff, 0x0f, 0x01};

		msg = invalid_tag_message__unpack(NULL, sizeof buf, buf);
		assert(msg != NULL);
		assert(msg->base.n_unknown_fields == 1);
		assert(msg->base.unknown_fields[0].tag == 536870911);
		invalid_tag_message__free_unpacked(msg, NULL);
	}

	return EXIT_SUCCESS;
}
