/* A bool field with any wire type but varint is an error. */
#include <assert.h>
#include <stdio.h>

#include "t/bool-wire-type/bool-wire-type.pb-c.h"

static void
must_fail(const ProtobufCMessageDescriptor *d, const uint8_t *data, size_t len)
{
	assert(protobuf_c_message_unpack(d, NULL, len, data) == NULL);
}

int
main(void)
{
	/* field `one` as a string "ab", a fixed32 and a fixed64 */
	static const uint8_t string[] = { 0x0a, 0x02, 'a', 'b' };
	static const uint8_t fixed32[] = { 0x0d, 1, 0, 0, 0 };
	static const uint8_t fixed64[] = { 0x09, 1, 0, 0, 0, 0, 0, 0, 0 };
	/* `many` as a fixed32 (a length-prefixed one would be packed) */
	static const uint8_t many[] = { 0x15, 1, 0, 0, 0 };
	/* the member of the oneof as a string */
	static const uint8_t picked[] = { 0x1a, 0x01, 'a' };
	/* what is right: one = true; many = {true, false}, packed or not */
	static const uint8_t good[] = { 0x08, 0x01, 0x10, 0x01, 0x12, 0x01, 0x00, 0x18, 0x01 };
	BoolWireType__Bools *m;

	must_fail(&bool_wire_type__bools__descriptor, string, sizeof string);
	must_fail(&bool_wire_type__bools__descriptor, fixed32, sizeof fixed32);
	must_fail(&bool_wire_type__bools__descriptor, fixed64, sizeof fixed64);
	must_fail(&bool_wire_type__bools__descriptor, many, sizeof many);
	must_fail(&bool_wire_type__bools__descriptor, picked, sizeof picked);
	must_fail(&bool_wire_type__required__descriptor, string, sizeof string);
	must_fail(&bool_wire_type__required__descriptor, fixed32, sizeof fixed32);

	m = bool_wire_type__bools__unpack(NULL, sizeof good, good);
	assert(m != NULL && m->has_one && m->one);
	assert(m->n_many == 2 && m->many[0] && !m->many[1]);
	assert(m->choice_case == BOOL_WIRE_TYPE__BOOLS__CHOICE_PICKED && m->picked);
	bool_wire_type__bools__free_unpacked(m, NULL);

	puts("bool-wire-type: ok");
	return 0;
}
