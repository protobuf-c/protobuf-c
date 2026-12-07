/*
 * Tests for the type registry (protobuf-c-registry.h).
 */

#include "t/test-assert.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <protobuf-c/protobuf-c-registry.h>
#include "t/registry/registry.pb-c.h"
#include "t/registry/registry-top.pb-c.h"
#include "t/registry/registry-root.pb-c.h"

#define OUTER (&reg__sub__outer__descriptor)
#define INNER (&reg__sub__outer__inner__descriptor)
#define OTHER (&reg__sub__other__descriptor)
#define COLOR (&reg__sub__color__descriptor)
#define SVC (&reg__sub__svc__svc_descriptor)
#define TOP (&reg__top__descriptor)
#define ROOTLESS (&rootless__descriptor)

/* ---- an allocator that counts, and can be made to fail ---- */

typedef struct {
	long live;
	long allocs;
	long fail_after;		/* fail every allocation after this many; -1: never */
} Counter;

static void *
count_alloc(void *data, size_t size)
{
	Counter *c = data;

	if (c->fail_after >= 0 && c->allocs >= c->fail_after)
		return NULL;
	c->allocs++;
	c->live++;
	return malloc(size);
}

static void
count_free(void *data, void *p)
{
	Counter *c = data;

	if (p != NULL)
		c->live--;
	free(p);
}

/* ---- tests ---- */

static void
test_empty(void)
{
	ProtobufCRegistry *r = protobuf_c_registry_new(NULL);
	ProtobufCRegistryNamespace *root;

	test_assert(r != NULL);
	root = protobuf_c_registry_root(r);
	test_assert(root != NULL && strcmp(protobuf_c_registry_namespace_name(root), "") == 0);
	test_assert(strcmp(protobuf_c_registry_namespace_full_name(root), "") == 0);
	test_assert(protobuf_c_registry_namespace_parent(root) == NULL);
	test_assert(protobuf_c_registry_namespace_n_namespaces(root) == 0 &&
	       protobuf_c_registry_namespace_n_messages(root) == 0 &&
	       protobuf_c_registry_namespace_n_enums(root) == 0 &&
	       protobuf_c_registry_namespace_n_services(root) == 0);
	test_assert(protobuf_c_registry_find_message(r, "reg.sub.Outer") == NULL);
	test_assert(protobuf_c_registry_find_message(r, "") == NULL);
	test_assert(protobuf_c_registry_find_message(r, NULL) == NULL);
	test_assert(protobuf_c_registry_find_namespace(r, "reg") == NULL);
	test_assert(protobuf_c_registry_find_namespace(r, "") == root);
	test_assert(strcmp(protobuf_c_registry_error(r), "") == 0);
	protobuf_c_registry_free(r);
	protobuf_c_registry_free(NULL);
}

static void
test_add_and_find(void)
{
	ProtobufCRegistry *r = protobuf_c_registry_new(NULL);

	/* a message, with everything its fields lead to (and a cycle: Outer
	 * has an Outer) */
	test_assert(protobuf_c_registry_add_message_deep(r, OUTER));
	test_assert(protobuf_c_registry_find_message(r, "reg.sub.Outer") == OUTER);
	test_assert(protobuf_c_registry_find_message(r, ".reg.sub.Outer") == OUTER);
	test_assert(protobuf_c_registry_find_message(r, "reg.sub.Outer.Inner") == INNER);
	test_assert(protobuf_c_registry_find_message(r, "reg.sub.Outer.ByNameEntry") != NULL);
	test_assert(protobuf_c_registry_find_enum(r, "reg.sub.Color") == COLOR);
	/* and no more than that */
	test_assert(protobuf_c_registry_find_message(r, "reg.sub.Other") == NULL);
	test_assert(protobuf_c_registry_find_service(r, "reg.sub.Svc") == NULL);

	/* a service, with its methods' messages */
	test_assert(protobuf_c_registry_add_service_deep(r, SVC));
	test_assert(protobuf_c_registry_find_service(r, "reg.sub.Svc") == SVC);
	test_assert(protobuf_c_registry_find_message(r, "reg.sub.Other") == OTHER);

	/* single descriptors, in other namespaces, and the root */
	test_assert(protobuf_c_registry_add_message(r, TOP));
	test_assert(protobuf_c_registry_add_message(r, ROOTLESS));
	test_assert(protobuf_c_registry_find_message(r, "reg.Top") == TOP);
	test_assert(protobuf_c_registry_find_message(r, "Rootless") == ROOTLESS);
	test_assert(protobuf_c_registry_find_message(r, ".Rootless") == ROOTLESS);

	/* wrong things are not found */
	test_assert(protobuf_c_registry_find_message(r, "reg.sub.outer") == NULL);
	test_assert(protobuf_c_registry_find_message(r, "reg.sub") == NULL);
	test_assert(protobuf_c_registry_find_message(r, "reg.sub.Outer.") == NULL);
	test_assert(protobuf_c_registry_find_message(r, "reg.sub.Color") == NULL);	/* an enum */
	test_assert(protobuf_c_registry_find_enum(r, "reg.sub.Outer") == NULL);	/* a message */
	test_assert(protobuf_c_registry_find_message(r, "sub.Outer") == NULL);
	test_assert(protobuf_c_registry_find_message(r, "reg..sub.Outer") == NULL);

	/* adding again changes nothing and is fine */
	test_assert(protobuf_c_registry_add_message(r, OUTER));
	test_assert(protobuf_c_registry_add_message_deep(r, OUTER));
	test_assert(protobuf_c_registry_add_enum(r, COLOR));
	test_assert(protobuf_c_registry_add_service(r, SVC));
	{
		ProtobufCRegistryNamespace *sub = protobuf_c_registry_find_namespace(r, "reg.sub");

		test_assert(protobuf_c_registry_namespace_n_messages(sub) == 2);
	}
	protobuf_c_registry_free(r);
}

static void
test_namespaces(void)
{
	ProtobufCRegistry *r = protobuf_c_registry_new(NULL);
	ProtobufCRegistryNamespace *root, *reg, *sub, *outer;

	test_assert(protobuf_c_registry_add_service_deep(r, SVC));
	test_assert(protobuf_c_registry_add_message(r, TOP));
	test_assert(protobuf_c_registry_add_message(r, ROOTLESS));

	root = protobuf_c_registry_root(r);
	test_assert(protobuf_c_registry_namespace_n_namespaces(root) == 1);
	test_assert(protobuf_c_registry_namespace_n_messages(root) == 1 &&
	       protobuf_c_registry_namespace_message(root, 0) == ROOTLESS);
	reg = protobuf_c_registry_namespace_namespace(root, 0);
	test_assert(strcmp(protobuf_c_registry_namespace_name(reg), "reg") == 0);
	test_assert(strcmp(protobuf_c_registry_namespace_full_name(reg), "reg") == 0);
	test_assert(protobuf_c_registry_namespace_parent(reg) == root);
	test_assert(protobuf_c_registry_namespace_find_namespace(root, "reg") == reg);
	test_assert(protobuf_c_registry_find_namespace(r, "reg") == reg);
	test_assert(protobuf_c_registry_namespace_n_messages(reg) == 1 &&
	       protobuf_c_registry_namespace_message(reg, 0) == TOP);
	test_assert(protobuf_c_registry_namespace_find_message(reg, "Top") == TOP);
	test_assert(protobuf_c_registry_namespace_find_message(reg, "reg.Top") == NULL);

	sub = protobuf_c_registry_namespace_find_namespace(reg, "sub");
	test_assert(sub != NULL && protobuf_c_registry_find_namespace(r, "reg.sub") == sub &&
	       protobuf_c_registry_find_namespace(r, ".reg.sub") == sub);
	test_assert(strcmp(protobuf_c_registry_namespace_name(sub), "sub") == 0 &&
	       strcmp(protobuf_c_registry_namespace_full_name(sub), "reg.sub") == 0 &&
	       protobuf_c_registry_namespace_parent(sub) == reg);

	/* in order of name */
	test_assert(protobuf_c_registry_namespace_n_messages(sub) == 2);
	test_assert(protobuf_c_registry_namespace_message(sub, 0) == OTHER);
	test_assert(protobuf_c_registry_namespace_message(sub, 1) == OUTER);
	test_assert(protobuf_c_registry_namespace_message(sub, 2) == NULL);
	test_assert(protobuf_c_registry_namespace_n_enums(sub) == 1 &&
	       protobuf_c_registry_namespace_enum(sub, 0) == COLOR);
	test_assert(protobuf_c_registry_namespace_n_services(sub) == 1 &&
	       protobuf_c_registry_namespace_service(sub, 0) == SVC);
	test_assert(protobuf_c_registry_namespace_find_service(sub, "Svc") == SVC);
	test_assert(protobuf_c_registry_namespace_find_enum(sub, "Color") == COLOR);
	test_assert(protobuf_c_registry_namespace_find_enum(sub, "Outer") == NULL);

	/* the nested types of a message are in a namespace of its name, which
	 * is beside the message itself */
	outer = protobuf_c_registry_namespace_find_namespace(sub, "Outer");
	test_assert(outer != NULL && protobuf_c_registry_find_namespace(r, "reg.sub.Outer") == outer);
	test_assert(strcmp(protobuf_c_registry_namespace_full_name(outer), "reg.sub.Outer") == 0);
	test_assert(protobuf_c_registry_namespace_n_messages(outer) == 2);
	test_assert(strcmp(protobuf_c_registry_namespace_message(outer, 0)->name,
		      "reg.sub.Outer.ByNameEntry") == 0);
	test_assert(protobuf_c_registry_namespace_message(outer, 1) == INNER);
	test_assert(protobuf_c_registry_namespace_find_message(sub, "Outer") == OUTER);
	test_assert(protobuf_c_registry_namespace_find_message(outer, "Inner") == INNER);
	test_assert(protobuf_c_registry_namespace_find_namespace(outer, "Inner") == NULL);
	protobuf_c_registry_free(r);
}

typedef struct {
	const char *names[16];
	int n;
	int stop_at;
} Names;

static protobuf_c_boolean
collect_message(const ProtobufCMessageDescriptor *d, void *data)
{
	Names *n = data;

	n->names[n->n++] = d->name;
	return n->stop_at == 0 || n->n < n->stop_at;
}

static protobuf_c_boolean
collect_enum(const ProtobufCEnumDescriptor *d, void *data)
{
	Names *n = data;

	n->names[n->n++] = d->name;
	return 1;
}

static protobuf_c_boolean
collect_service(const ProtobufCSvcDescriptor *d, void *data)
{
	Names *n = data;

	n->names[n->n++] = d->service->name;
	return 1;
}

static void
test_iteration(void)
{
	ProtobufCRegistry *r = protobuf_c_registry_new(NULL);
	ProtobufCRegistryNamespace *root = protobuf_c_registry_root(r);
	Names n;
	int i;

	test_assert(protobuf_c_registry_add_service_deep(r, SVC));
	test_assert(protobuf_c_registry_add_message(r, TOP));
	test_assert(protobuf_c_registry_add_message(r, ROOTLESS));

	/* a namespace's own, then its children's, depth first, in order */
	memset(&n, 0, sizeof n);
	test_assert(protobuf_c_registry_namespace_foreach_message(root, collect_message, &n));
	{
		static const char *const want[] = {
			"Rootless", "reg.Top", "reg.sub.Other", "reg.sub.Outer",
			"reg.sub.Outer.ByNameEntry", "reg.sub.Outer.Inner"
		};

		test_assert(n.n == 6);
		for (i = 0; i < 6; i++)
			test_assert(strcmp(n.names[i], want[i]) == 0);
	}
	/* below one namespace only */
	memset(&n, 0, sizeof n);
	test_assert(protobuf_c_registry_namespace_foreach_message(
		protobuf_c_registry_find_namespace(r, "reg.sub.Outer"), collect_message, &n));
	test_assert(n.n == 2);
	/* stopping */
	memset(&n, 0, sizeof n);
	n.stop_at = 3;
	test_assert(!protobuf_c_registry_namespace_foreach_message(root, collect_message, &n));
	test_assert(n.n == 3);
	memset(&n, 0, sizeof n);
	test_assert(protobuf_c_registry_namespace_foreach_enum(root, collect_enum, &n));
	test_assert(n.n == 1 && strcmp(n.names[0], "reg.sub.Color") == 0);
	memset(&n, 0, sizeof n);
	test_assert(protobuf_c_registry_namespace_foreach_service(root, collect_service, &n));
	test_assert(n.n == 1 && strcmp(n.names[0], "reg.sub.Svc") == 0);
	protobuf_c_registry_free(r);
}

static void
test_conflicts_and_bad_names(void)
{
	ProtobufCRegistry *r = protobuf_c_registry_new(NULL);
	ProtobufCMessageDescriptor copy = *OUTER;
	ProtobufCEnumDescriptor ecopy = *COLOR;
	ProtobufCServiceDescriptor sinner = *SVC->service;
	ProtobufCSvcDescriptor scopy = *SVC;

	test_assert(protobuf_c_registry_add_message(r, OUTER));
	test_assert(protobuf_c_registry_add_enum(r, COLOR));
	test_assert(protobuf_c_registry_add_service(r, SVC));
	scopy.service = &sinner;

	/* the same name from another descriptor, even an identical copy */
	test_assert(!protobuf_c_registry_add_message(r, &copy));
	test_assert(strstr(protobuf_c_registry_error(r), "reg.sub.Outer") != NULL);
	test_assert(protobuf_c_registry_find_message(r, "reg.sub.Outer") == OUTER);

	/* a name is used once per namespace, whatever it names */
	ecopy.name = "reg.sub.Outer";
	test_assert(!protobuf_c_registry_add_enum(r, &ecopy));
	test_assert(strstr(protobuf_c_registry_error(r), "used by a message") != NULL);
	sinner.name = "reg.sub.Color";
	test_assert(!protobuf_c_registry_add_service(r, &scopy));
	test_assert(strstr(protobuf_c_registry_error(r), "used by a enum") != NULL);
	copy.name = "reg.sub.Svc";
	test_assert(!protobuf_c_registry_add_message(r, &copy));
	/* but a namespace of that name is allowed: Outer is also a scope */
	copy.name = "reg.sub.Outer.Inner2";
	test_assert(protobuf_c_registry_add_message(r, &copy));
	/* and the same name in another namespace */
	copy.name = "other.Outer";
	test_assert(protobuf_c_registry_add_message(r, &copy));
	test_assert(protobuf_c_registry_find_message(r, "other.Outer") == &copy);

	/* names that are not names */
	{
		static const char *const bad[] = {
			"", ".Foo", "Foo.", "a..b", "a b", "a.\tb", "a\x7f"
		};
		size_t i;

		for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
			ProtobufCMessageDescriptor d = *OUTER;

			d.name = bad[i];
			test_assert(!protobuf_c_registry_add_message(r, &d));
		}
		{
			ProtobufCMessageDescriptor d = *OUTER;

			d.name = NULL;
			test_assert(!protobuf_c_registry_add_message(r, &d));
			test_assert(!protobuf_c_registry_add_message(r, NULL));
			test_assert(!protobuf_c_registry_add_enum(r, NULL));
			test_assert(!protobuf_c_registry_add_service(r, NULL));
			test_assert(!protobuf_c_registry_add_message_deep(r, NULL));
		}
	}
	/* a refused add leaves no namespace behind */
	{
		ProtobufCMessageDescriptor d = *OUTER;
		ProtobufCRegistryNamespace *root = protobuf_c_registry_root(r);
		size_t before = protobuf_c_registry_namespace_n_namespaces(root);

		d.name = "brandnew.sub.Outer";
		test_assert(protobuf_c_registry_add_message(r, &d));
		test_assert(protobuf_c_registry_namespace_n_namespaces(root) == before + 1);
		d.name = "fresh.sub..Outer";
		test_assert(!protobuf_c_registry_add_message(r, &d));
		test_assert(protobuf_c_registry_find_namespace(r, "fresh") == NULL);
	}
	protobuf_c_registry_free(r);
}

static void
test_allocator(void)
{
	Counter c = { 0, 0, -1 };
	ProtobufCAllocator a = { count_alloc, count_free, &c };
	ProtobufCRegistry *r;
	long fail;

	r = protobuf_c_registry_new(&a);
	test_assert(r != NULL && c.live > 0);
	test_assert(protobuf_c_registry_add_service_deep(r, SVC));
	test_assert(protobuf_c_registry_add_message(r, TOP));
	test_assert(protobuf_c_registry_add_message(r, ROOTLESS));
	protobuf_c_registry_free(r);
	test_assert(c.live == 0);

	/* out of memory, at every point: refusals, and nothing is leaked */
	for (fail = 0; fail < 80; fail++) {
		c.live = c.allocs = 0;
		c.fail_after = fail;
		r = protobuf_c_registry_new(&a);
		if (r != NULL) {
			(void) protobuf_c_registry_add_service_deep(r, SVC);
			(void) protobuf_c_registry_add_message(r, TOP);
			(void) protobuf_c_registry_add_message(r, ROOTLESS);
			/* whatever was added is found, and is right */
			{
				const ProtobufCMessageDescriptor *d =
					protobuf_c_registry_find_message(r, "reg.sub.Other");

				test_assert(d == NULL || d == OTHER);
			}
			protobuf_c_registry_free(r);
		}
		test_assert(c.live == 0);
	}
}

static void
test_json_resolver(void)
{
	ProtobufCRegistry *r = protobuf_c_registry_new(NULL);

	test_assert(protobuf_c_registry_add_message_deep(r, OTHER));
	test_assert(protobuf_c_registry_json_resolve(r, "reg.sub.Outer.Inner") == INNER);
	test_assert(protobuf_c_registry_json_resolve(r, "reg.sub.Nope") == NULL);
	test_assert(protobuf_c_registry_json_resolve(NULL, "reg.sub.Other") == NULL);
	protobuf_c_registry_free(r);
}

int
main(void)
{
	test_empty();
	test_add_and_find();
	test_namespaces();
	test_iteration();
	test_conflicts_and_bad_names();
	test_allocator();
	test_json_resolver();
	puts("registry: ok");
	return 0;
}
