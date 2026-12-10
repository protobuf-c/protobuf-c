#include <assert.h>
#include <stdint.h>
#include <stdlib.h>

#include "t/discard-unknown/discard-unknown.pb-c.h"

/* n = 7, and an unknown varint field 15 */
static const uint8_t with_unknown[] = { 0x08, 7, 0x78, 5 };
/* inner { n = 3, an unknown field }, and an unknown field of its own */
static const uint8_t inner_unknown[] = { 0x12, 4, 0x08, 3, 0x78, 5, 0x78, 5 };

int main(void)
{
	DiscardUnknown__Dropping *d;
	DiscardUnknown__Keeping *k;
	DiscardUnknown__Keeping__Inner *ki;
	DiscardUnknown__Keeping__Discarding *kd;

	/* the file's setting */
	d = discard_unknown__dropping__unpack(NULL, sizeof with_unknown, with_unknown);
	assert(d != NULL && d->n == 7 && d->base.n_unknown_fields == 0);
	discard_unknown__dropping__free_unpacked(d, NULL);

	/* the setting of the message that unpack() is for covers what is inside */
	d = discard_unknown__dropping__unpack(NULL, sizeof inner_unknown, inner_unknown);
	assert(d != NULL && d->inner != NULL && d->inner->n == 3);
	assert(d->base.n_unknown_fields == 0);
	assert(d->inner->base.n_unknown_fields == 0);
	discard_unknown__dropping__free_unpacked(d, NULL);

	/* overridden by the message, and so are the messages inside it */
	k = discard_unknown__keeping__unpack(NULL, sizeof with_unknown, with_unknown);
	assert(k != NULL && k->n == 7 && k->base.n_unknown_fields == 1);
	discard_unknown__keeping__free_unpacked(k, NULL);
	k = discard_unknown__keeping__unpack(NULL, sizeof inner_unknown, inner_unknown);
	assert(k != NULL && k->inner != NULL && k->inner->base.n_unknown_fields == 1);
	assert(k->base.n_unknown_fields == 1);
	discard_unknown__keeping__free_unpacked(k, NULL);

	/* a nested message follows the one that contains it, until it says */
	ki = discard_unknown__keeping__inner__unpack(NULL, sizeof with_unknown, with_unknown);
	assert(ki != NULL && ki->base.n_unknown_fields == 1);
	discard_unknown__keeping__inner__free_unpacked(ki, NULL);
	kd = discard_unknown__keeping__discarding__unpack(NULL, sizeof with_unknown, with_unknown);
	assert(kd != NULL && kd->n == 7 && kd->base.n_unknown_fields == 0);
	discard_unknown__keeping__discarding__free_unpacked(kd, NULL);

	/* unpack_with_options() takes the options as they are given */
	{
		ProtobufCUnpackOptions options = PROTOBUF_C_UNPACK_OPTIONS_INIT;
		ProtobufCError error;

		d = discard_unknown__dropping__unpack_with_options(&options,
			sizeof with_unknown, with_unknown, &error);
		assert(d != NULL && d->base.n_unknown_fields == 1);
		assert(error.code == PROTOBUF_C_ERROR_OK);
		discard_unknown__dropping__free_unpacked(d, NULL);

		options.unknown_fields_policy = PROTOBUF_C_UNKNOWN_FIELDS_DISCARD;
		d = discard_unknown__dropping__unpack_with_options(&options,
			sizeof inner_unknown, inner_unknown, NULL);
		assert(d != NULL && d->base.n_unknown_fields == 0);
		assert(d->inner->base.n_unknown_fields == 0);
		discard_unknown__dropping__free_unpacked(d, NULL);

		/* Keeping says no and so has no such function (nor does Inner,
		 * inside it), but Discarding, inside it, says yes */
		options.unknown_fields_policy = PROTOBUF_C_UNKNOWN_FIELDS_KEEP;
		kd = discard_unknown__keeping__discarding__unpack_with_options(
			&options, sizeof with_unknown, with_unknown, &error);
		assert(kd != NULL && kd->base.n_unknown_fields == 1);
		discard_unknown__keeping__discarding__free_unpacked(kd, NULL);

		assert(discard_unknown__dropping__unpack_with_options(&options,
			1, (const uint8_t *) "\x78", &error) == NULL);
		assert(error.code == PROTOBUF_C_ERROR_INVALID_ARGUMENT);
		protobuf_c_error_clear(&error);
	}

	/* the policy that fails, also for what is inside */
	{
		static const uint8_t known[] = { 0x08, 7, 0x12, 2, 0x08, 3 };
		DiscardUnknown__Failing *f;

		f = discard_unknown__failing__unpack(NULL, sizeof known, known);
		assert(f != NULL && f->n == 7 && f->inner->n == 3);
		discard_unknown__failing__free_unpacked(f, NULL);
		assert(discard_unknown__failing__unpack(NULL, sizeof with_unknown,
							with_unknown) == NULL);
		assert(discard_unknown__failing__unpack(NULL, sizeof inner_unknown,
							inner_unknown) == NULL);
	}

	/* what is not valid is still not valid */
	{
		static const uint8_t cut[] = { 0x78 };

		assert(discard_unknown__dropping__unpack(NULL, sizeof cut, cut) == NULL);
	}
	return EXIT_SUCCESS;
}
