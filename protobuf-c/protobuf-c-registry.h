/*
 * Copyright (c) 2026, The protobuf-c authors.
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *
 *     * Redistributions of source code must retain the above copyright
 *       notice, this list of conditions and the following disclaimer.
 *
 *     * Redistributions in binary form must reproduce the above copyright
 *       notice, this list of conditions and the following disclaimer in the
 *       documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
 * LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 */

/*! \file
 * \brief protobuf-c public API for the type registry.
 */

#ifndef PROTOBUF_C_REGISTRY_H
#define PROTOBUF_C_REGISTRY_H

#include <stddef.h>

#include <protobuf-c/protobuf-c.h>
#include <protobuf-c/protobuf-c-svc.h>

PROTOBUF_C__BEGIN_DECLS

/**
 * \defgroup registry Type registry
 *
 * A registry finds message, enum and service descriptors by name, and lists
 * them. It is what is needed wherever a name has to be turned into a type at
 * run time: the type of a `google.protobuf.Any` for JSON, a method for a gateway,
 * the messages of a package for a tool.
 *
~~~{.c}
ProtobufCRegistry *reg = protobuf_c_registry_new(NULL);

// the message, and everything its fields refer to
protobuf_c_registry_add_message_deep(reg, &foo__bar__descriptor);
protobuf_c_registry_add_service(reg, &foo__bar_service__descriptor);

const ProtobufCMessageDescriptor *d =
        protobuf_c_registry_find_message(reg, "foo.Bar.Nested");

// everything in the package "foo", in order
ProtobufCRegistryNamespace *ns = protobuf_c_registry_find_namespace(reg, "foo");
for (size_t i = 0; i < protobuf_c_registry_namespace_n_messages(ns); i++)
        puts(protobuf_c_registry_namespace_message(ns, i)->name);
~~~
 *
 * Names are the qualified names of the .proto language ("foo.bar.Baz"), as in
 * the `name` member of the descriptors; a leading '.' is accepted in lookups.
 *
 * **Namespaces.** The names form a tree of ::ProtobufCRegistryNamespace: each
 * dotted prefix of a name is one, so "foo.bar.Baz" is in the namespace "foo.bar"
 * of the namespace "foo" of the root (whose name is ""). The registry does not
 * know which prefixes are packages and which are messages, and does not need
 * to: a message `Outer` has its nested types in the namespace "Outer" of its
 * own namespace, next to itself. In one namespace, a name is used by at most one
 * message, enum or service (as in the .proto language); a namespace of the
 * same name may exist besides.
 *
 * **Lifetime.** The registry holds pointers to descriptors, which it does not
 * copy or own: they must outlive it (descriptors of generated code do). It
 * owns only its own tables, which protobuf_c_registry_free() frees.
 *
 * A registry may be searched by several threads at once, but not while it is
 * being changed.
 *
 * @{
 */

/*
 * Services are kept as ProtobufCSvcDescriptor (generated as
 * `<service>__svc_descriptor`), which knows which methods stream and points to
 * the ProtobufCServiceDescriptor (`->service`).
 */
typedef struct ProtobufCRegistry ProtobufCRegistry;
/* Google__Protobuf__FileDescriptorSet, of "google/protobuf/descriptor.pb-c.h" */
struct Google__Protobuf__FileDescriptorSet;
struct Google__Protobuf__DescriptorProto;
struct Google__Protobuf__EnumDescriptorProto;
struct Google__Protobuf__ServiceDescriptorProto;
typedef struct ProtobufCRegistryNamespace ProtobufCRegistryNamespace;

/** Make an empty registry. `allocator` may be NULL for malloc and free. NULL
 *  on out of memory. */
PROTOBUF_C__API
ProtobufCRegistry *
protobuf_c_registry_new(ProtobufCAllocator *allocator);

/** Free the registry and its namespaces (not the descriptors). NULL is
 *  allowed. */
PROTOBUF_C__API
void
protobuf_c_registry_free(ProtobufCRegistry *registry);

/**
 * Add a descriptor. Returns true, also if this very descriptor is already in
 * the registry (adding is idempotent). Returns false, and sets the text that
 * protobuf_c_registry_error() returns, if the name is not a valid one, is
 * already used in its namespace by another descriptor (even if it describes the
 * same type: say, from a second copy of the same generated code), or memory
 * ran out. A failed call adds no descriptor.
 */
PROTOBUF_C__API
protobuf_c_boolean
protobuf_c_registry_add_message(ProtobufCRegistry *registry,
				const ProtobufCMessageDescriptor *descriptor);

PROTOBUF_C__API
protobuf_c_boolean
protobuf_c_registry_add_enum(ProtobufCRegistry *registry,
			     const ProtobufCEnumDescriptor *descriptor);

PROTOBUF_C__API
protobuf_c_boolean
protobuf_c_registry_add_service(ProtobufCRegistry *registry,
				const ProtobufCSvcDescriptor *descriptor);

/**
 * Add a message and all the messages and enums that its fields refer to, and
 * they refer to... (the closure of what the generated descriptors point to,
 * which includes the entries of maps). Stops at the first failure; what was
 * added before stays.
 */
PROTOBUF_C__API
protobuf_c_boolean
protobuf_c_registry_add_message_deep(ProtobufCRegistry *registry,
				     const ProtobufCMessageDescriptor *descriptor);

/** Add a service, and the input and output messages of its methods, deeply
 *  (see protobuf_c_registry_add_message_deep()). */
PROTOBUF_C__API
protobuf_c_boolean
protobuf_c_registry_add_service_deep(ProtobufCRegistry *registry,
				     const ProtobufCSvcDescriptor *descriptor);

/**
 * Add everything in a manifest, the descriptors of a .proto file made by
 * protoc-gen-c (see ProtobufCManifest). Like the other adds it is idempotent,
 * and all or nothing as far as names go: if any name is invalid or already used
 * by another descriptor, nothing is added (and protobuf_c_registry_error()
 * says which name). It can still stop part way if memory runs out.
 */
PROTOBUF_C__API
protobuf_c_boolean
protobuf_c_registry_add_manifest(ProtobufCRegistry *registry,
				 const ProtobufCManifest *manifest);

/**
 * Add several manifests, as one: a name that two of them use for different
 * descriptors is a conflict too, and nothing is added. This is what the
 * `<tag>__register_all()` function that protoc-gen-c generates calls.
 */
PROTOBUF_C__API
protobuf_c_boolean
protobuf_c_registry_add_manifests(ProtobufCRegistry *registry, size_t n_manifests,
				  const ProtobufCManifest *const *manifests);

/** What went wrong in the last failed call that added something; "" if
 *  nothing has. Valid until the next such call. */
PROTOBUF_C__API
const char *
protobuf_c_registry_error(const ProtobufCRegistry *registry);

/** @name Lookup by qualified name
 *  NULL if there is none. A leading '.' is ignored. @{ */
PROTOBUF_C__API
const ProtobufCMessageDescriptor *
protobuf_c_registry_find_message(const ProtobufCRegistry *registry, const char *name);

/**
 * Looks a message type up by its full name, for the JSON reader and writer of
 * protobuf-c (resolving `Any`): it is a `ProtobufCJsonResolveFn`, with the
 * registry as `user_data`. NULL if `registry` is NULL or has no such message.
 */
PROTOBUF_C__API
const ProtobufCMessageDescriptor *
protobuf_c_registry_json_resolve(void *registry, const char *type_name);

PROTOBUF_C__API
const ProtobufCEnumDescriptor *
protobuf_c_registry_find_enum(const ProtobufCRegistry *registry, const char *name);

PROTOBUF_C__API
const ProtobufCSvcDescriptor *
protobuf_c_registry_find_service(const ProtobufCRegistry *registry, const char *name);

/** The namespace of that qualified name ("foo.bar"); "" is the root. */
PROTOBUF_C__API
ProtobufCRegistryNamespace *
protobuf_c_registry_find_namespace(const ProtobufCRegistry *registry, const char *name);
/** @} */

/** The root namespace, whose name is "" and which has no parent. */
PROTOBUF_C__API
ProtobufCRegistryNamespace *
protobuf_c_registry_root(const ProtobufCRegistry *registry);

/**
 * @name Namespaces
 * What is in a namespace is kept in order of name (byte-wise), so that
 * iterating gives the same order every time. The pointers are valid until the
 * registry is freed, whatever is added meanwhile; the counts are of the moment.
 * @{
 */

/** The unqualified name ("bar" in "foo.bar"); "" for the root. */
PROTOBUF_C__API
const char *
protobuf_c_registry_namespace_name(const ProtobufCRegistryNamespace *ns);

/** The qualified name ("foo.bar"); "" for the root. */
PROTOBUF_C__API
const char *
protobuf_c_registry_namespace_full_name(const ProtobufCRegistryNamespace *ns);

/** The enclosing namespace, NULL for the root. */
PROTOBUF_C__API
ProtobufCRegistryNamespace *
protobuf_c_registry_namespace_parent(const ProtobufCRegistryNamespace *ns);

PROTOBUF_C__API
size_t
protobuf_c_registry_namespace_n_namespaces(const ProtobufCRegistryNamespace *ns);
PROTOBUF_C__API
ProtobufCRegistryNamespace *
protobuf_c_registry_namespace_namespace(const ProtobufCRegistryNamespace *ns, size_t i);

PROTOBUF_C__API
size_t
protobuf_c_registry_namespace_n_messages(const ProtobufCRegistryNamespace *ns);
PROTOBUF_C__API
const ProtobufCMessageDescriptor *
protobuf_c_registry_namespace_message(const ProtobufCRegistryNamespace *ns, size_t i);

PROTOBUF_C__API
size_t
protobuf_c_registry_namespace_n_enums(const ProtobufCRegistryNamespace *ns);
PROTOBUF_C__API
const ProtobufCEnumDescriptor *
protobuf_c_registry_namespace_enum(const ProtobufCRegistryNamespace *ns, size_t i);

PROTOBUF_C__API
size_t
protobuf_c_registry_namespace_n_services(const ProtobufCRegistryNamespace *ns);
PROTOBUF_C__API
const ProtobufCSvcDescriptor *
protobuf_c_registry_namespace_service(const ProtobufCRegistryNamespace *ns, size_t i);

/** Lookup by unqualified name within this namespace; NULL if none. */
PROTOBUF_C__API
ProtobufCRegistryNamespace *
protobuf_c_registry_namespace_find_namespace(const ProtobufCRegistryNamespace *ns,
					     const char *name);
PROTOBUF_C__API
const ProtobufCMessageDescriptor *
protobuf_c_registry_namespace_find_message(const ProtobufCRegistryNamespace *ns,
					   const char *name);
PROTOBUF_C__API
const ProtobufCEnumDescriptor *
protobuf_c_registry_namespace_find_enum(const ProtobufCRegistryNamespace *ns,
					const char *name);
PROTOBUF_C__API
const ProtobufCSvcDescriptor *
protobuf_c_registry_namespace_find_service(const ProtobufCRegistryNamespace *ns,
					   const char *name);
/** @} */

/**
 * @name Iterating everything below a namespace
 * Call `fn` for every message (enum, service) in the namespace and in all the
 * namespaces below it: first those of the namespace, then those of each
 * child in order, depth first. `fn` returns true to go on; if it returns
 * false, the walk stops and the function returns false.
 * @{
 */
typedef protobuf_c_boolean (*ProtobufCRegistryMessageFn)(
	const ProtobufCMessageDescriptor *descriptor, void *user_data);
typedef protobuf_c_boolean (*ProtobufCRegistryEnumFn)(
	const ProtobufCEnumDescriptor *descriptor, void *user_data);
typedef protobuf_c_boolean (*ProtobufCRegistryServiceFn)(
	const ProtobufCSvcDescriptor *descriptor, void *user_data);

PROTOBUF_C__API
protobuf_c_boolean
protobuf_c_registry_namespace_foreach_message(const ProtobufCRegistryNamespace *ns,
					      ProtobufCRegistryMessageFn fn,
					      void *user_data);
PROTOBUF_C__API
protobuf_c_boolean
protobuf_c_registry_namespace_foreach_enum(const ProtobufCRegistryNamespace *ns,
					   ProtobufCRegistryEnumFn fn, void *user_data);
PROTOBUF_C__API
protobuf_c_boolean
protobuf_c_registry_namespace_foreach_service(const ProtobufCRegistryNamespace *ns,
					      ProtobufCRegistryServiceFn fn,
					      void *user_data);
/** @} */

/**
 * \defgroup registryparse Parsing .proto files into a registry
 *
 * protobuf_c_registry_parse_proto_string() reads the text of a .proto file and
 * makes descriptors for the messages and enums in it, which work like those of
 * generated code: with them, protobuf_c_message_unpack(), _pack(), _init() and
 * the JSON reader and writer handle messages that no compiler has seen. A
 * message of such a type is not a C struct you wrote, so you reach its members
 * through the descriptor (offsets, types), as for the JSON reader's messages.
 *
~~~{.c}
ProtobufCRegistryResult result;

if (!protobuf_c_registry_parse_proto_string(reg, strlen(text), text, &result))
        fprintf(stderr, "line %zu, column %zu: %s\n", result.line, result.column,
                result.message);
else
        for (size_t i = 0; i < result.n_messages; i++)
                puts(result.messages[i]->name);
protobuf_c_registry_result_clear(&result);
~~~
 *
 * The descriptors are added to the registry only if the whole text is good
 * (all or nothing); the registry then owns them, and they live as long as it
 * does. The names the text uses that it does not define are looked up in the
 * registry, so a text can build on what was added before (this takes the place
 * of `import`, which is accepted but not followed).
 *
 * **Supported**: `syntax = "proto2"` and `"proto3"` (the default is proto2),
 * `package`, messages (nested too), enums (with `allow_alias`), fields of all
 * scalar types, enums and messages, with the labels `optional`, `required`,
 * `repeated`, and `optional` in proto3, `oneof`, `map<K, V>`, the field options
 * `default`, `packed`, `deprecated` and `json_name`, `reserved` (names,
 * numbers and ranges, which are checked), and `service` with its methods. Comments, any layout of white space,
 * and string escapes are as in protoc.
 *
 * **Accepted and ignored**: `import`, `option` statements and the options not
 * listed above, `extensions` ranges, `extend` blocks and the enum value,
 * method and message options.
 *
 * **Not supported** (an error): editions, groups.
 *
 * @{
 */

typedef enum {
	PROTOBUF_C_REGISTRY_OK = 0,
	/** The text is not valid .proto syntax. */
	PROTOBUF_C_REGISTRY_ERROR_SYNTAX,
	/** Valid, but not supported: an edition, a group. */
	PROTOBUF_C_REGISTRY_ERROR_UNSUPPORTED,
	/** A name defined twice in the same scope: types, fields, enum values. */
	PROTOBUF_C_REGISTRY_ERROR_DUPLICATE,
	/** A field number out of range (1 to 536870911, not 19000 to 19999),
	 *  used twice, or reserved. */
	PROTOBUF_C_REGISTRY_ERROR_FIELD_NUMBER,
	/** A type name that is defined neither in the text nor in the registry. */
	PROTOBUF_C_REGISTRY_ERROR_UNRESOLVED,
	/** An option with a bad value: a default of the wrong type or on a field
	 *  that cannot have one, `packed` on what cannot be packed. */
	PROTOBUF_C_REGISTRY_ERROR_OPTION,
	/** Another rule of the language: the first value of a proto3 enum is not
	 *  zero, a `required` field in proto3, an empty oneof, a bad map key. */
	PROTOBUF_C_REGISTRY_ERROR_SEMANTIC,
	/** The text is good, but a name in it is already used in the registry
	 *  (by another descriptor); nothing was added. */
	PROTOBUF_C_REGISTRY_ERROR_CONFLICT,
	/** Out of memory. */
	PROTOBUF_C_REGISTRY_ERROR_NOMEM
} ProtobufCRegistryErrorCode;

/**
 * What protobuf_c_registry_parse_proto_string() found. It need not be
 * initialized (the function sets all of it), but must be cleared with
 * protobuf_c_registry_result_clear() once the function has been called.
 */
typedef struct ProtobufCRegistryResult {
	/** ::PROTOBUF_C_REGISTRY_OK (0) if the function returned true. */
	ProtobufCRegistryErrorCode code;
	/** Where the problem is: line and column (both counted from 1, a tab is
	 *  one column) and the offset of the byte in the text (from 0). All 0
	 *  if there is no problem. */
	size_t line, column, byte_offset;
	/** A description, NUL terminated (cut if very long): "" if there is no
	 *  problem. */
	char message[256];
	/**
	 * The messages and enums the text defines, nested ones and the entry
	 * messages of maps included, in the order they are declared (a message
	 * before those nested in it). They are set whenever the descriptors
	 * were made complete, which is when the text is good: also when they
	 * could not be added to the registry (code
	 * ::PROTOBUF_C_REGISTRY_ERROR_CONFLICT), when they are valid to look at
	 * but belong to the result, not to the registry, and last until
	 * protobuf_c_registry_result_clear(). After a syntax or other error
	 * there are none. When they were added, they last as long as the
	 * registry.
	 */
	size_t n_messages;
	const ProtobufCMessageDescriptor *const *messages;
	size_t n_enums;
	const ProtobufCEnumDescriptor *const *enums;
	/** The services, likewise. */
	size_t n_services;
	const ProtobufCSvcDescriptor *const *services;

	/* private */
	ProtobufCAllocator *allocator_;
	void *arena_;
} ProtobufCRegistryResult;

/**
 * Parse the `str_len` bytes at `str` as a .proto file and, if it is good,
 * add the messages and enums it defines to `registry` (see above). Returns
 * true if that worked. If not, it returns false, nothing is added, and
 * `result` says why (and, if it is a conflict with the registry, what was
 * parsed). A refused text leaves the registry as it was, except that, if
 * memory runs out while it is being added, some of its descriptors may be
 * there (they are then owned by the registry, and stay valid).
 *
 * `registry` may be NULL, to check a text: names that it does not define
 * cannot then be resolved, and the descriptors belong to `result`. `result`
 * may be NULL if you do not want it.
 */
PROTOBUF_C__API
protobuf_c_boolean
protobuf_c_registry_parse_proto_string(ProtobufCRegistry *registry,
				       size_t str_len, const char *str,
				       ProtobufCRegistryResult *result);

/** Free what `result` holds (not what the registry took over), and make it
 *  an empty result with code OK. Safe to call twice. */
PROTOBUF_C__API
void
protobuf_c_registry_result_clear(ProtobufCRegistryResult *result);

/** @} */

/**
 * \defgroup registrydescriptors Adding descriptor.proto messages
 *
 * A FileDescriptorSet, as `protoc --descriptor_set_out` writes, or as a
 * server's reflection service gives it, makes descriptors just as
 * protobuf_c_registry_parse_proto_string() does: of the messages, enums and
 * services. Files of proto2, proto3 and edition 2023 are understood;
 * extensions and custom options are ignored; groups (and delimited fields)
 * are an error. Types that the set uses but does not define must be in the
 * registry.
 *
 * Unlike the parser, it accepts a name that the registry has already, if the
 * registry's definition is the same as far as descriptors can tell (and then
 * keeps that one, and makes references to it); any difference is
 * ::PROTOBUF_C_REGISTRY_ERROR_CONFLICT. All or nothing, as for the parser;
 * the lines and columns of a result are 0.
 *
 * @{
 */

PROTOBUF_C__API
protobuf_c_boolean
protobuf_c_registry_add_file_descriptor_set(
	ProtobufCRegistry *registry,
	const struct Google__Protobuf__FileDescriptorSet *set,
	ProtobufCRegistryResult *result);

/** The same for the bytes of a packed FileDescriptorSet. */
PROTOBUF_C__API
protobuf_c_boolean
protobuf_c_registry_add_file_descriptor_set_data(
	ProtobufCRegistry *registry, size_t len, const uint8_t *data,
	ProtobufCRegistryResult *result);

/** @} */

/**
 * \defgroup describing Making descriptor.proto messages from descriptors
 *
 * The other way round: a descriptor, generated or made by a registry, is
 * described by the messages of descriptor.proto (see
 * <google/protobuf/descriptor.pb-c.h>), which can be packed, to be sent to a
 * peer or written with a descriptor set, and read again by
 * protobuf_c_registry_add_file_descriptor_set().
 *
 * A runtime descriptor keeps less than the .proto file said, so what is made
 * is an approximation that agrees on the wire and in JSON:
 *
 *  - file names and imports are made up;
 *  - oneofs are named "oneof_<first field>";
 *  - the syntax of a type is deduced (proto2 or proto3; never editions);
 *  - custom options, comments, reserved ranges, extensions and the extension
 *    ranges are lost, and so is the declaration order of fields and values.
 *
 * Descriptors without names (optimize_for = CODE_SIZE) cannot be described:
 * the functions return NULL.
 *
 * Each function returns one result, allocated with `allocator` (NULL for
 * malloc), which is freed as a whole by protobuf_c_descriptor_proto_free().
 * NULL is returned if memory runs out or a descriptor has no name. Nothing in
 * a result may be freed separately; the result does not refer to the
 * descriptors it was made from.
 *
 * @{
 */

/**
 * One message type. The entry types of its map fields are its nested types;
 * other nested types are not included, since a runtime descriptor does not
 * list them (use protobuf_c_file_descriptor_set_new() for those). Whether the
 * message is proto3 is deduced from it alone.
 */
PROTOBUF_C__API
struct Google__Protobuf__DescriptorProto *
protobuf_c_descriptor_proto_new(const ProtobufCMessageDescriptor *message,
				ProtobufCAllocator *allocator);

PROTOBUF_C__API
struct Google__Protobuf__EnumDescriptorProto *
protobuf_c_enum_descriptor_proto_new(const ProtobufCEnumDescriptor *enum_descriptor,
				     ProtobufCAllocator *allocator);

PROTOBUF_C__API
struct Google__Protobuf__ServiceDescriptorProto *
protobuf_c_service_descriptor_proto_new(const ProtobufCSvcDescriptor *service,
					ProtobufCAllocator *allocator);

/** What to describe; everything these refer to is described too. */
typedef struct ProtobufCDescriptorList {
	size_t n_messages;
	const ProtobufCMessageDescriptor *const *messages;
	size_t n_enums;
	const ProtobufCEnumDescriptor *const *enums;
	size_t n_services;
	const ProtobufCSvcDescriptor *const *services;
} ProtobufCDescriptorList;

/**
 * A set of files that together define everything in `list` and what it refers
 * to, each after the files it imports. There is a file for each package and
 * syntax; where that would make imports circular, the types of the packages
 * involved get files of their own (types that refer to each other sharing
 * one). A type that is nested in a message that was not reached is put in an
 * empty message of that name.
 */
PROTOBUF_C__API
struct Google__Protobuf__FileDescriptorSet *
protobuf_c_file_descriptor_set_new(const ProtobufCDescriptorList *list,
				   ProtobufCAllocator *allocator);

/** Free a result of one of the functions above. NULL is allowed. */
PROTOBUF_C__API
void
protobuf_c_descriptor_proto_free(void *result);

/** @} */

PROTOBUF_C__END_DECLS

#endif /* PROTOBUF_C_REGISTRY_H */
