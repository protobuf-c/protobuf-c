# A mutation API for protobuf-c

Today a program builds a message by assigning to the struct, and has to keep
`has_` flags, oneof cases, repeated counts and memory ownership right by hand.
The generator option `setters` adds functions that do it.

The idea comes from
[#724](https://github.com/protobuf-c/protobuf-c/pull/724) by @rcmcdonald91
(`protobuf_c_message_new()` and `_free()`); `protobuf_c_message_copy()` is the
clone function of [#731](https://github.com/protobuf-c/protobuf-c/pull/731) by
@ZEACENT.

```proto
syntax = "proto2";
package demo;

message Address { optional string city = 1; }

message Person {
  optional string name = 1;
  optional int32 age = 2;
  optional bytes photo = 3;
  optional Address home = 4;
  repeated string nicknames = 5;
  repeated Address previous = 6;
  oneof contact { string email = 7; int64 phone = 8; }
}
```

## Before and after

### Building a message

Today, with the `__INIT` macros: every piece is a variable of its own, and the
counts, `has_` flags and oneof case are set by hand.

```c
/* before */
Demo__Address home = DEMO__ADDRESS__INIT;
Demo__Address paris = DEMO__ADDRESS__INIT;
Demo__Address turin = DEMO__ADDRESS__INIT;
Demo__Address *previous[] = { &paris, &turin };
char *nicknames[] = { "Countess", "AAL" };
Demo__Person p = DEMO__PERSON__INIT;

p.name = "Ada";
p.has_age = 1;
p.age = 36;
home.city = "London";
p.home = &home;
p.n_nicknames = 2;
p.nicknames = nicknames;
paris.city = "Paris";
turin.city = "Turin";
p.n_previous = 2;
p.previous = previous;
p.contact_case = DEMO__PERSON__CONTACT_EMAIL;
p.email = "ada@example.com";

send(&p);
/* nothing to free; p is good only while all those variables are */
```

With the setters, one object owns everything, and there is nothing to keep
consistent. (The calls that allocate return false or `NULL` if there is no
memory; the checks are left out here.)

```c
/* after */
const char *nicknames[] = { "Countess", "AAL" };
Demo__Person *p = demo__person__new(NULL);
Demo__Address **previous;

demo__person__name__set(p, "Ada", NULL);
demo__person__age__set(p, 36, NULL);
demo__address__city__set(demo__person__home__set_new(p, NULL), "London", NULL);
demo__person__nicknames__append_n(p, 2, nicknames, NULL);
previous = demo__person__previous__append_new_n(p, 2, NULL);
demo__address__city__set(previous[0], "Paris", NULL);
demo__address__city__set(previous[1], "Turin", NULL);
demo__person__email__set(p, "ada@example.com", NULL);

send(p);
demo__person__free_unpacked(p, NULL);
```

### Changing a message that was received

This is where the difference is largest. By hand:

```c
/* before */
Demo__Person *p_orig = demo__person__unpack(NULL, len, data);
Demo__Person p = *p_orig;

p.name = "Ada Lovelace";

char **names = malloc((p.n_nicknames + 1) * sizeof *names);
if (p.n_nicknames > 0)
	memcpy(names, p.nicknames, p.n_nicknames * sizeof(*names));
names[p.n_nicknames] = "Lady Lovelace";
p.nicknames = names;
p.n_nicknames++;

p.contact_case = DEMO__PERSON__CONTACT_PHONE;
p.phone = 5551234;

send(&p);		/* p borrows from p_orig: use it before freeing that */

demo__person__free_unpacked(p_orig, NULL);
free(names);
```

```c
/* after */
Demo__Person *p = demo__person__unpack(NULL, len, data);

demo__person__name__set(p, "Ada Lovelace", NULL);
demo__person__nicknames__append(p, "Lady Lovelace", NULL);
demo__person__phone__set(p, 5551234, NULL);	/* frees the email */

send(p);

demo__person__free_unpacked(p, NULL);
```

## Generated only on request

`protoc --c_out=setters:DIR ...`. Without the option the output is unchanged.
With it the structs are still unchanged.

The functions are `static inline`. Each message's declarations are with its other
methods, so the header reads as the API; the definitions are all at the end, out
of the way.

`libprotobuf-c` gains these public functions, declared in `protobuf-c.h`:

```c
ProtobufCMessage *protobuf_c_message_copy(const ProtobufCMessage *, ProtobufCAllocator *);
protobuf_c_boolean protobuf_c_message_copy_onto(ProtobufCMessage *dst, const ProtobufCMessage *src, ProtobufCAllocator *);
protobuf_c_boolean protobuf_c_message_merge(ProtobufCMessage *dst, const ProtobufCMessage *src, ProtobufCAllocator *);
void protobuf_c_message_clear_unpacked(ProtobufCMessage *, ProtobufCAllocator *);
```

`copy` is a deep copy, unknown fields included, which
`protobuf_c_message_free_unpacked()` releases. The others are described under
"Per message".

The helpers that the generated functions share (`protobuf_c_setters_*`) are
ordinary functions of the library too, declared in `protobuf-c-mutations.h`,
which the generated header includes. All of this is in
`protobuf-c/protobuf-c-mutations.c`.

## Names

The verb comes last: `<message>__<field>__<verb>`, and `<message>__<verb>` for
the whole message.

A field can have the same name as a nested message (`message Home` and `home`),
whose functions start the same way. So no field verb is one that a message has
(`init`, `get_packed_size`, `pack`, `pack_to_buffer`, `unpack`, `free_unpacked`,
`new`, `copy`, `assign`, `copy_onto`, `merge`, `clear`). That is why emptying a repeated
field is `clear_all` and not `clear`.

## Unpacked messages

**In an unpacked message, the struct and everything it points to are allocated
by one allocator.** Only a field's default (and the shared empty string) is
pointed to without being owned. `protobuf_c_message_free_unpacked()` releases
it, struct included.

The name is for that way of allocating, not for where the message came from.
`__unpack()` makes unpacked messages, and so do `__new()`, `__copy()`,
`protobuf_c_message_copy()`, and `__init()` **of allocated memory**, followed
only by the functions here.

**The functions that change a message need its contents to be owned in that
way.** The struct itself may be elsewhere (on the stack, or inside another
struct), set up by `__init()` or `__copy_onto()`. Such a message is not an
unpacked one: release its contents with `__clear()`, and never give it to
`free_unpacked()`.

A message whose contents point to a string literal, a stack object, or anything
else the program assigned must not be changed with these functions: replacing
that field would free it.

A field's default is static, and no function frees it. A default is known by its
address: a value that merely equals it, such as `name__set(m, "the default")`, is
a copy like any other.

With `option (pb_c_file).const_strings = true`, string members are
`const char *`, which makes it easy to assign a literal to one. Do not do that to
a message that these functions will change.

**Allocation sizes are lower bounds.** Every allocation holds at least what its
count or length says (`n_F` elements, a `len` bytes, a string and its NUL) and
may be larger. So nothing may rely on an allocation being exactly that size, and
nothing may assume there is spare room after it. This keeps messages built in
different ways (unpacked, copied, set field by field, or by a future builder)
usable together.

A message does not remember its allocator, so every function that may allocate
or free takes one. `NULL` means `malloc`, `realloc` and `free`. Passing a
different allocator from the one the message was built with is a bug.

## Errors

A function that allocates returns false (or `NULL`) if there is no memory, and
then **the message is as it was**. The new value is made before the old one is
freed, so a source may be part of the destination:
`name__set(p, p->name, NULL)` is allowed. The one exception: the values given to
`append_n` must not be inside the array being appended to, which may move. And a
`merge` that runs out of memory may have merged some fields: see below.

## Per message

| Function | Effect |
|---|---|
| `M__new(a)` | allocate and initialize |
| `M__copy(const M *, a)` | `protobuf_c_message_copy()`, typed |
| `M__assign(dst, const M *src, a)` | `dst` becomes a copy of `src`; its old contents are freed |
| `M__copy_onto(dst, const M *src, a)` | `dst` becomes a copy of `src`; what was in `dst` is not looked at |
| `M__merge(dst, const M *src, a)` | `protobuf_c_message_merge()`, typed |
| `M__clear(m, a)` | free the contents and return to the initialized state |

* `assign` copies `src` onto a temporary struct, then clears `dst` and moves the
  copy into it. So `src` may be inside `dst`, and if memory runs out `dst` is as
  it was. Assigning a message to itself does nothing.
* `copy_onto` is for a `dst` that holds nothing: uninitialized memory, such as a
  struct on the stack or inside another struct. Anything `dst` did own is leaked.
  Release such a `dst` with `M__clear()`, which frees the contents and not the
  struct. If memory runs out, `dst` is left empty and
  initialized.
* `clear` (`protobuf_c_message_clear_unpacked()`) frees the fields and the
  unknown fields and puts back the state `__init()` gives. It allocates nothing
  and cannot fail.

### Merge

`merge` is protobuf's merge (C++ `MergeFrom`):

* a field set in `src` replaces the one in `dst`;
* a sub-message set in both is merged, field by field;
* a repeated field gets `src`'s elements appended;
* a oneof member selected in `src` replaces the one in `dst`;
* unknown fields are appended;
* a field unset in `src`, or a proto3 field without presence that is zero or
  empty there, leaves `dst` alone.

The contents of `dst` must be owned, as above; `src` need not, as it is only read, but it
must not be inside `dst`. A sub-message that `dst` already has is merged where it
is, so pointers to it stay valid. Arrays that grow may move.

If memory runs out, `merge` returns false with `dst` still valid, to be used or
freed, but possibly with only some of `src` merged into it.

`setters` cannot be used with `gen_init_helpers = false`: the functions need
`M__init()`.

## Per field

`M` is the message type, `F` the field name.

| Field | Functions |
|---|---|
| string | `M__F__set(m, const char *, a)`, `M__F__set_take(m, char *, a)` |
| bytes | `M__F__set(m, size_t, const uint8_t *, a)`, `M__F__set_take(m, size_t, uint8_t *, a)` |
| message | `M__F__set_new(m, a)`, `M__F__set_copy(m, const Sub *, a)`, `M__F__set_take(m, Sub *, a)` |
| optional scalar or enum | `M__F__set(m, value, a)` |
| any optional or oneof field | `M__F__unset(m, a)` |
| a oneof `O` as a whole | `M__O__oneof_reset(m, a)` |

* `set` on a oneof member frees whichever member was selected, then selects this
  one. All oneof members get `set`, scalars included.
* `set_new` replaces the sub-message with a new, initialized one and returns it.
* `set_take` passes ownership to the message. The value must have been made by
  the same allocator. `NULL` is the same as `unset`.
* `unset` frees the value and restores the default: `has_F = 0`, the default
  pointer, or a oneof with nothing selected (only if `F` is the selected one).
* `oneof_reset` frees whichever member of the oneof is selected, and selects
  none.
* Proto3 fields without presence, and `required` scalars, get no setter: an
  assignment does the job.

## Repeated fields

| Elements | Functions |
|---|---|
| scalars and enums | `M__F__append(m, value, a)`, `M__F__append_n(m, n, const T *, a)` |
| strings | `M__F__append(m, const char *, a)`, `M__F__append_n(m, n, const char *const *, a)`, `M__F__append_take(m, char *, a)` |
| bytes | `M__F__append(m, size_t, const uint8_t *, a)`, `M__F__append_take(...)` |
| messages | `M__F__append_new(m, a)`, `M__F__append_new_n(m, n, a)`, `M__F__append_copy(m, const Sub *, a)`, `M__F__append_take(m, Sub *, a)` |
| all | `M__F__clear_all(m, a)` |

* `append_new` returns the new element. `append_new_n` returns a pointer to the
  first of the `n` new element pointers (`&m->F[old_count]`), valid until the
  field next changes.
* `clear_all` frees the elements and the array.

### Appending one at a time is quadratic

Each append sizes the array explicitly. The struct records a count and no
capacity, so there is never known to be room for one more.

* With a `NULL` allocator the array grows with `realloc`, which can often extend
  it where it is. Nothing promises that.
* With an allocator of your own there is no `realloc`: each append allocates a
  new array, copies the whole old one and frees it, so appending `n` elements
  one at a time costs O(n²).

**Prefer `append_n` and `append_new_n`,** which resize once:

```c
/* n resizes */
for (i = 0; i < n; i++)
	demo__person__nicknames__append(p, names[i], NULL);

/* one */
demo__person__nicknames__append_n(p, n, names, NULL);

/* messages: make them all, then fill them in */
Demo__Address **added = demo__person__previous__append_new_n(p, n, NULL);
for (i = 0; i < n; i++)
	demo__address__city__set(added[i], cities[i], NULL);
```

When the number is not known in advance, collect the elements first. A builder
API (below) is the intended answer to that.

## Later: a builder

A generated builder could keep capacities beside the message while it is being
filled, so that appending one at a time costs amortized O(1), and then hand over
an ordinary message. Since allocations may be larger than their counts, it need
not shrink the arrays first. To be designed once these functions exist.

## Later: `merge_take`

`protobuf_c_message_merge_take(dst, src, allocator)` would merge as `merge` does,
but consume `src`, an unpacked message of the same allocator: its contents move
into `dst` without being copied, and the rest is freed. The name follows
`set_take` and `append_take`. It is what unpacking does with a message that occurs
twice, so one implementation could serve `merge`, `merge_take` and unpacking.

## Not in this version

Removing or inserting one element of a repeated field, lookup by key in map
fields (a map is a repeated field of entries here), and reserving capacity.

## Open questions

1. **`clear_all`.** Is it the right name for emptying a repeated field?
2. **A failed `merge`.** Is a partly merged `dst` acceptable? Leaving it
   untouched means doing every allocation before changing anything, which makes
   the code noticeably longer.
