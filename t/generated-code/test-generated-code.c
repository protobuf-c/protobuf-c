#ifdef PROTO3
#include "t/test-proto3.pb-c.h"
#else
#include "t/test.pb-c.h"
#endif
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#ifdef PROTO3
/* Pack two LookupResults back to back and unpack them as one, so the second
 * merges into the first, and check the merged person's bytes field.  A proto3
 * bytes field has no has_ flag: an empty value is the default, and the latter
 * value wins unless it is empty. */
static void
check_photo_merge (const char *first_photo, const char *second_photo,
                   const char *want)
{
  Foo__Person person1 = FOO__PERSON__INIT;
  Foo__Person person2 = FOO__PERSON__INIT;
  Foo__LookupResult result1 = FOO__LOOKUP_RESULT__INIT;
  Foo__LookupResult result2 = FOO__LOOKUP_RESULT__INIT;
  size_t len1, len2;
  uint8_t *packed;
  Foo__LookupResult *merged;

  person1.photo.len = strlen (first_photo);
  person1.photo.data = (uint8_t *) first_photo;
  person2.photo.len = strlen (second_photo);
  person2.photo.data = (uint8_t *) second_photo;
  result1.person = &person1;
  result2.person = &person2;

  len1 = foo__lookup_result__get_packed_size (&result1);
  len2 = foo__lookup_result__get_packed_size (&result2);
  packed = malloc (len1 + len2);
  assert (packed != NULL);
  assert (foo__lookup_result__pack (&result1, packed) == len1);
  assert (foo__lookup_result__pack (&result2, packed + len1) == len2);
  merged = foo__lookup_result__unpack (NULL, len1 + len2, packed);
  free (packed);

  assert (merged != NULL);
  assert (merged->person != NULL);
  assert (merged->person->photo.len == strlen (want));
  assert (memcmp (merged->person->photo.data, want, strlen (want)) == 0);
  foo__lookup_result__free_unpacked (merged, NULL);
}
#endif

int main(void)
{
  Foo__Person__PhoneNumber__Comment comment = FOO__PERSON__PHONE_NUMBER__COMMENT__INIT;
  Foo__Person__PhoneNumber phone = FOO__PERSON__PHONE_NUMBER__INIT;
  Foo__Person__PhoneNumber *phone_numbers[1];
  Foo__Person person = FOO__PERSON__INIT;
  Foo__Person *person2;
  unsigned char simple_pad[8];
  size_t size, size2;
  unsigned char *packed;
  ProtobufCBufferSimple bs = PROTOBUF_C_BUFFER_SIMPLE_INIT (simple_pad);
#ifdef PROTO3
  Foo__MergeOneofInner inner1 = FOO__MERGE_ONEOF_INNER__INIT;
  Foo__MergeOneofInner inner2 = FOO__MERGE_ONEOF_INNER__INIT;
  Foo__MergeOneofOuter outer1 = FOO__MERGE_ONEOF_OUTER__INIT;
  Foo__MergeOneofOuter outer2 = FOO__MERGE_ONEOF_OUTER__INIT;
  Foo__MergeOneofOuter *oneof_outer;
  unsigned char *oneof_packed;
  size_t oneof_len1, oneof_len2;
#endif

  comment.comment = "protobuf-c guy";

  phone.number = "1234";
#ifndef PROTO3
  phone.has_type = 1;
#endif
  phone.type = FOO__PERSON__PHONE_TYPE__WORK;
  phone.comment = &comment;

  phone_numbers[0] = &phone;

  person.name = "dave b";
  person.id = 42;
  person.n_phone = 1;
  person.phone = phone_numbers;

  size = foo__person__get_packed_size (&person);
  packed = malloc (size);
  assert (packed);

  size2 = foo__person__pack (&person, packed);

  assert (size == size2);
  foo__person__pack_to_buffer (&person, &bs.base);
  assert (bs.len == size);
  assert (memcmp (bs.data, packed, size) == 0);

  PROTOBUF_C_BUFFER_SIMPLE_CLEAR (&bs);

  person2 = foo__person__unpack (NULL, size, packed);
  assert (person2 != NULL);
  assert (person2->id == 42);
#ifndef PROTO3
  assert (person2->email == NULL);
#else
  assert (strcmp (person2->email, "") == 0);
#endif
  assert (strcmp (person2->name, "dave b") == 0);
  assert (person2->n_phone == 1);
  assert (strcmp (person2->phone[0]->number, "1234") == 0);
  assert (person2->phone[0]->type == FOO__PERSON__PHONE_TYPE__WORK);
  assert (strcmp (person2->phone[0]->comment->comment, "protobuf-c guy") == 0);

  foo__person__free_unpacked (person2, NULL);
  free (packed);

#ifdef PROTO3
  check_photo_merge ("abc", "", "abc");	/* the empty latter value is the default */
  check_photo_merge ("", "x", "x");
  check_photo_merge ("abc", "x", "x");	/* both set: the latter wins */

  /* Merging a submessage whose oneof is unset in the latter instance must
   * keep the selected string from the earlier instance. */
  inner1.choice_case = FOO__MERGE_ONEOF_INNER__CHOICE_TEXT;
  inner1.text = "hello";
  outer1.inner = &inner1;
  outer2.inner = &inner2;

  oneof_len1 = foo__merge_oneof_outer__get_packed_size (&outer1);
  oneof_len2 = foo__merge_oneof_outer__get_packed_size (&outer2);
  oneof_packed = malloc (oneof_len1 + oneof_len2);
  assert (oneof_packed != NULL);
  assert (foo__merge_oneof_outer__pack (&outer1, oneof_packed) == oneof_len1);
  assert (foo__merge_oneof_outer__pack (&outer2,
                                       oneof_packed + oneof_len1) ==
          oneof_len2);
  oneof_outer = foo__merge_oneof_outer__unpack (NULL,
                                                oneof_len1 + oneof_len2,
                                                oneof_packed);
  free (oneof_packed);
  assert (oneof_outer != NULL);
  assert (oneof_outer->inner != NULL);
  assert (oneof_outer->inner->choice_case ==
          FOO__MERGE_ONEOF_INNER__CHOICE_TEXT);
  assert (strcmp (oneof_outer->inner->text, "hello") == 0);
  foo__merge_oneof_outer__free_unpacked (oneof_outer, NULL);
#endif

  printf ("test succeeded.\n");

  return 0;
}
