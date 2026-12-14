#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "t/issue794/issue794.pb-c.h"

int main(void)
{
	{
		// Tag is a constructed value that will cause undefined behavior in old versions
		// of parse_tag_and_wiretype(). The tag value also exceeds the 2^29-1 limit on
		// protobuf tag values, which was not checked by old versions of protobuf-c.
		static const uint8_t wire[] = {
			0x80, 0x80, 0x80, 0x80, 0x7f, 0x00,
		};
		M *m = m__unpack(NULL, sizeof(wire), wire);
		assert(m == NULL);
	}

	return EXIT_SUCCESS;
}
