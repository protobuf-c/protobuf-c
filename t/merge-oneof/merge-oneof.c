/* Merging two occurrences of a message that has oneofs. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "t/merge-oneof/merge-oneof.pb-c.h"

static MergeOneof__Outer *
unpack(const uint8_t *data, size_t len)
{
	return merge_oneof__outer__unpack(NULL, len, data);
}

int
main(void)
{
	/* inner {plain: 1}, inner {plain: 2}: neither sets a oneof */
	static const uint8_t neither[] = { 0x0a, 0x02, 0x08, 0x01, 0x0a, 0x02, 0x08, 0x02 };
	/* inner {number: 5}, inner {plain: 2}: the earlier one's oneof stays */
	static const uint8_t earlier[] = { 0x0a, 0x02, 0x10, 0x05, 0x0a, 0x02, 0x08, 0x02 };
	/* inner {text: "a"}, inner {number: 7}: the latter wins */
	static const uint8_t both[] = { 0x0a, 0x03, 0x1a, 0x01, 'a', 0x0a, 0x02, 0x10, 0x07 };
	/* inner {}, inner {second: 9}: only the latter sets one */
	static const uint8_t latter[] = { 0x0a, 0x00, 0x0a, 0x02, 0x20, 0x09 };
	MergeOneof__Outer *m;

	m = unpack(neither, sizeof neither);
	assert(m != NULL && m->inner->plain == 2);
	assert(m->inner->choice_case == MERGE_ONEOF__INNER__CHOICE__NOT_SET);
	assert(m->inner->other_case == MERGE_ONEOF__INNER__OTHER__NOT_SET);
	merge_oneof__outer__free_unpacked(m, NULL);

	m = unpack(earlier, sizeof earlier);
	assert(m != NULL && m->inner->plain == 2);
	assert(m->inner->choice_case == MERGE_ONEOF__INNER__CHOICE_NUMBER &&
	       m->inner->number == 5);
	merge_oneof__outer__free_unpacked(m, NULL);

	m = unpack(both, sizeof both);
	assert(m != NULL && m->inner->choice_case == MERGE_ONEOF__INNER__CHOICE_NUMBER &&
	       m->inner->number == 7);
	merge_oneof__outer__free_unpacked(m, NULL);

	m = unpack(latter, sizeof latter);
	assert(m != NULL && m->inner->other_case == MERGE_ONEOF__INNER__OTHER_SECOND &&
	       m->inner->second == 9);
	merge_oneof__outer__free_unpacked(m, NULL);

	puts("merge-oneof: ok");
	return 0;
}
