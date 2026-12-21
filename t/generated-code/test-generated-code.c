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
  static const unsigned char merged_person_data[] = {
    0x0a, 0x02, 0x10, 0x05,
    0x0a, 0x05, 0x1a, 0x03, 'a', '@', 'b',
  };
  static const unsigned char merged_neg_zero_earlier_data[] = {
    0x0a, 0x05, 0x0d, 0x00, 0x00, 0x00, 0x80,
    0x0a, 0x09, 0x11, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xf0, 0x3f,
  };
  static const unsigned char merged_neg_zero_latter_data[] = {
    0x0a, 0x05, 0x0d, 0x00, 0x00, 0xa0, 0x40,
    0x0a, 0x05, 0x0d, 0x00, 0x00, 0x00, 0x80,
  };
  Foo__LookupResult *lookup;
  Foo__MergeScalarOuter *merged_scalar;
  uint32_t float_bits;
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

  /* Merging duplicate proto3 submessage fields must keep fields that are
   * absent from the latter instance. */
  lookup = foo__lookup_result__unpack (NULL,
                                       sizeof (merged_person_data),
                                       merged_person_data);
  assert (lookup != NULL);
  assert (lookup->person != NULL);
  assert (lookup->person->id == 5);
  assert (strcmp (lookup->person->email, "a@b") == 0);
  foo__lookup_result__free_unpacked (lookup, NULL);

  /* -0.0 has a non-zero bit pattern and must not be treated as default. */
  merged_scalar = foo__merge_scalar_outer__unpack
    (NULL, sizeof (merged_neg_zero_earlier_data),
     merged_neg_zero_earlier_data);
  assert (merged_scalar != NULL);
  assert (merged_scalar->inner != NULL);
  memcpy (&float_bits, &merged_scalar->inner->float_value,
          sizeof (float_bits));
  assert (float_bits == 0x80000000u);
  assert (merged_scalar->inner->double_value == 1.0);
  foo__merge_scalar_outer__free_unpacked (merged_scalar, NULL);

  merged_scalar = foo__merge_scalar_outer__unpack
    (NULL, sizeof (merged_neg_zero_latter_data),
     merged_neg_zero_latter_data);
  assert (merged_scalar != NULL);
  assert (merged_scalar->inner != NULL);
  memcpy (&float_bits, &merged_scalar->inner->float_value,
          sizeof (float_bits));
  assert (float_bits == 0x80000000u);
  foo__merge_scalar_outer__free_unpacked (merged_scalar, NULL);
#endif

  printf ("test succeeded.\n");

  return 0;
}
