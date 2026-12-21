#ifdef PROTO3
#include "t/test-proto3.pb-c.h"
#else
#include "t/test.pb-c.h"
#endif
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#ifdef PROTO3
/* proto3 optional fields: presence is tracked by a has_ flag, so an explicit
   zero is sent and an unset field is not. */
static void test_proto3_optional(void)
{
  Foo__TestProto3Optional m = FOO__TEST_PROTO3_OPTIONAL__INIT;
  Foo__TestProto3Optional *r;
  size_t n;
  uint8_t *b;

  assert (!m.has_count && !m.has_score && !m.has_flag && !m.has_blob);
  assert (m.label == NULL);
  n = foo__test_proto3_optional__get_packed_size (&m);
  assert (n == 0);

  m.has_count = 1;
  m.count = 0;
  n = foo__test_proto3_optional__get_packed_size (&m);
  b = malloc (n);
  assert (n == 2 && foo__test_proto3_optional__pack (&m, b) == n);
  assert (b[0] == 0x10 && b[1] == 0);
  r = foo__test_proto3_optional__unpack (NULL, n, b);
  assert (r != NULL && r->has_count && r->count == 0);
  assert (!r->has_score && !r->has_flag && !r->has_blob && r->label == NULL);
  foo__test_proto3_optional__free_unpacked (r, NULL);
  free (b);

  m.label = "";
  m.has_score = 1; m.score = 0;
  m.has_flag = 1; m.flag = 0;
  m.has_blob = 1; m.blob.len = 0; m.blob.data = NULL;
  m.choice_case = FOO__TEST_PROTO3_OPTIONAL__CHOICE_A;
  m.a = 0;
  n = foo__test_proto3_optional__get_packed_size (&m);
  b = malloc (n);
  assert (foo__test_proto3_optional__pack (&m, b) == n);
  r = foo__test_proto3_optional__unpack (NULL, n, b);
  assert (r != NULL);
  assert (r->has_count && r->has_score && r->has_flag && r->has_blob);
  assert (r->label != NULL && r->label[0] == 0);
  assert (r->choice_case == FOO__TEST_PROTO3_OPTIONAL__CHOICE_A);
  foo__test_proto3_optional__free_unpacked (r, NULL);
  free (b);

  /* an unset optional field is absent from the wire, and so reads as unset */
  r = foo__test_proto3_optional__unpack (NULL, 0, (const uint8_t *) "");
  assert (r != NULL && !r->has_count && r->label == NULL);
  assert (r->choice_case == FOO__TEST_PROTO3_OPTIONAL__CHOICE__NOT_SET);
  foo__test_proto3_optional__free_unpacked (r, NULL);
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
  test_proto3_optional ();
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

  printf ("test succeeded.\n");

  return 0;
}
