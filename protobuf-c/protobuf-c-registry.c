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

/*
 * The registry is a tree of namespaces, one per dotted prefix of the names,
 * each with sorted tables of its child namespaces, messages, enums and
 * services (sorted by unqualified name, found by binary search).
 */

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "protobuf-c-registry.h"
#include "protobuf-c-registry-internal.h"

/* An item of a table: the unqualified name (NUL terminated, in memory that
 * lives as long as the item) and the item. */
typedef struct {
	const char *key;
	void *item;
} Entry;

typedef struct {
	Entry *entries;
	size_t n, cap;
} Table;

struct ProtobufCRegistryNamespace {
	ProtobufCRegistry *registry;
	ProtobufCRegistryNamespace *parent;
	char *name;			/* unqualified */
	char *full_name;
	Table namespaces, messages, enums, services;
};

/* Things the registry keeps alive for as long as it lives. */
typedef struct Adopted Adopted;
struct Adopted {
	Adopted *next;			/* the one adopted before this */
	void *data;
	void (*destroy)(void *data);
};

struct ProtobufCRegistry {
	ProtobufCAllocator *allocator;
	ProtobufCRegistryNamespace *root;
	Adopted *adopted;
	char error[256];
};

static void *
sys_alloc(void *data, size_t size)
{
	(void) data;
	return malloc(size);
}

static void
sys_free(void *data, void *p)
{
	(void) data;
	free(p);
}

static ProtobufCAllocator sys_allocator = { sys_alloc, sys_free, NULL };

static void *
r_alloc(ProtobufCRegistry *r, size_t n)
{
	void *p = r->allocator->alloc(r->allocator->allocator_data, n);

	if (p != NULL)
		memset(p, 0, n);
	return p;
}

static void
r_free(ProtobufCRegistry *r, void *p)
{
	if (p != NULL)
		r->allocator->free(r->allocator->allocator_data, p);
}

static void
set_error(ProtobufCRegistry *r, const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(r->error, sizeof r->error, fmt, ap);
	va_end(ap);
}

/* ---- tables ---- */

/* Compare a table key with a name of `n` bytes that is not NUL terminated. */
static int
key_compare(const char *key, const char *name, size_t n)
{
	int c = strncmp(key, name, n);

	if (c != 0)
		return c;
	return key[n] == '\0' ? 0 : 1;
}

/* The index of the entry, or where it would go; *found says which. */
static size_t
table_search(const Table *t, const char *name, size_t n, int *found)
{
	size_t lo = 0, hi = t->n;

	while (lo < hi) {
		size_t mid = lo + (hi - lo) / 2;
		int c = key_compare(t->entries[mid].key, name, n);

		if (c == 0) {
			*found = 1;
			return mid;
		}
		if (c < 0)
			lo = mid + 1;
		else
			hi = mid;
	}
	*found = 0;
	return lo;
}

static void *
table_find(const Table *t, const char *name, size_t n)
{
	int found;
	size_t i = table_search(t, name, n, &found);

	return found ? t->entries[i].item : NULL;
}

static int
table_insert(ProtobufCRegistry *r, Table *t, size_t at, const char *key, void *item)
{
	if (t->n == t->cap) {
		size_t cap = t->cap ? t->cap * 2 : 4;
		Entry *ne = r_alloc(r, cap * sizeof *ne);

		if (ne == NULL) {
			set_error(r, "out of memory");
			return 0;
		}
		if (t->n > 0)
			memcpy(ne, t->entries, t->n * sizeof *ne);
		r_free(r, t->entries);
		t->entries = ne;
		t->cap = cap;
	}
	memmove(t->entries + at + 1, t->entries + at, (t->n - at) * sizeof *t->entries);
	t->entries[at].key = key;
	t->entries[at].item = item;
	t->n++;
	return 1;
}

/* ---- namespaces ---- */

static char *
r_strndup(ProtobufCRegistry *r, const char *s, size_t n)
{
	char *p = r_alloc(r, n + 1);

	if (p != NULL)
		memcpy(p, s, n);
	return p;
}

static void
namespace_free(ProtobufCRegistry *r, ProtobufCRegistryNamespace *ns)
{
	size_t i;

	for (i = 0; i < ns->namespaces.n; i++)
		namespace_free(r, ns->namespaces.entries[i].item);
	r_free(r, ns->namespaces.entries);
	r_free(r, ns->messages.entries);
	r_free(r, ns->enums.entries);
	r_free(r, ns->services.entries);
	r_free(r, ns->name);
	r_free(r, ns->full_name);
	r_free(r, ns);
}

ProtobufCRegistry *
protobuf_c_registry_new(ProtobufCAllocator *allocator)
{
	ProtobufCAllocator *a = allocator != NULL ? allocator : &sys_allocator;
	ProtobufCRegistry *r = a->alloc(a->allocator_data, sizeof *r);

	if (r == NULL)
		return NULL;
	memset(r, 0, sizeof *r);
	r->allocator = a;
	r->root = r_alloc(r, sizeof *r->root);
	if (r->root != NULL) {
		r->root->registry = r;
		r->root->name = r_strndup(r, "", 0);
		r->root->full_name = r_strndup(r, "", 0);
	}
	if (r->root == NULL || r->root->name == NULL || r->root->full_name == NULL) {
		protobuf_c_registry_free(r);
		return NULL;
	}
	return r;
}

void
protobuf_c_registry_free(ProtobufCRegistry *r)
{
	ProtobufCAllocator *a;

	if (r == NULL)
		return;
	a = r->allocator;
	if (r->root != NULL)
		namespace_free(r, r->root);
	while (r->adopted != NULL) {
		Adopted *ad = r->adopted;

		r->adopted = ad->next;
		ad->destroy(ad->data);
		a->free(a->allocator_data, ad);
	}
	a->free(a->allocator_data, r);
}

ProtobufCAllocator *
protobuf_c_registry__allocator(const ProtobufCRegistry *r)
{
	return r->allocator;
}

protobuf_c_boolean
protobuf_c_registry__adopt(ProtobufCRegistry *r, void *data, void (*destroy)(void *))
{
	Adopted *ad = r_alloc(r, sizeof *ad);

	if (ad == NULL)
		return 0;
	ad->data = data;
	ad->destroy = destroy;
	ad->next = r->adopted;
	r->adopted = ad;
	return 1;
}

/* The child namespace `name` of `parent`, made if need be. */
static ProtobufCRegistryNamespace *
namespace_child(ProtobufCRegistry *r, ProtobufCRegistryNamespace *parent,
		const char *name, size_t n, int create)
{
	int found;
	size_t at = table_search(&parent->namespaces, name, n, &found);
	ProtobufCRegistryNamespace *ns;
	size_t plen;

	if (found)
		return parent->namespaces.entries[at].item;
	if (!create)
		return NULL;
	ns = r_alloc(r, sizeof *ns);
	if (ns == NULL) {
		set_error(r, "out of memory");
		return NULL;
	}
	ns->registry = r;
	ns->parent = parent;
	ns->name = r_strndup(r, name, n);
	plen = strlen(parent->full_name);
	ns->full_name = r_alloc(r, plen + 1 + n + 1);
	if (ns->name == NULL || ns->full_name == NULL) {
		set_error(r, "out of memory");
		namespace_free(r, ns);
		return NULL;
	}
	if (plen > 0) {
		memcpy(ns->full_name, parent->full_name, plen);
		ns->full_name[plen] = '.';
		memcpy(ns->full_name + plen + 1, name, n);
	} else {
		memcpy(ns->full_name, name, n);
	}
	if (!table_insert(r, &parent->namespaces, at, ns->name, ns)) {
		namespace_free(r, ns);
		return NULL;
	}
	return ns;
}

/* The namespace of the dotted `path` of `len` bytes ("" is the root). */
static ProtobufCRegistryNamespace *
namespace_walk(ProtobufCRegistry *r, const char *path, size_t len, int create)
{
	ProtobufCRegistryNamespace *ns = r->root;
	size_t i = 0;

	while (i < len) {
		size_t j = i;

		while (j < len && path[j] != '.')
			j++;
		ns = namespace_child(r, ns, path + i, j - i, create);
		if (ns == NULL)
			return NULL;
		i = j + 1;
	}
	return ns;
}

/* ---- adding ---- */

typedef enum { K_MESSAGE, K_ENUM, K_SERVICE } Kind;

static const char *
kind_name(Kind k)
{
	return k == K_MESSAGE ? "message" : k == K_ENUM ? "enum" : "service";
}

/* Check the qualified name, and split it: `*key` is the last segment and the
 * namespace the part before. */
static int
split_name(ProtobufCRegistry *r, const char *name, Kind kind, const char **key,
	   size_t *ns_len)
{
	const char *dot, *p;

	if (name == NULL || name[0] == '\0') {
		set_error(r, "a %s descriptor without a name", kind_name(kind));
		return 0;
	}
	if (name[0] == '.' || name[strlen(name) - 1] == '.' || strstr(name, "..") != NULL) {
		set_error(r, "\"%s\" is not a valid name", name);
		return 0;
	}
	for (p = name; *p != '\0'; p++)
		if ((unsigned char) *p <= ' ' || (unsigned char) *p == 0x7f) {
			set_error(r, "\"%s\" is not a valid name", name);
			return 0;
		}
	dot = strrchr(name, '.');
	*key = dot != NULL ? dot + 1 : name;
	*ns_len = dot != NULL ? (size_t) (dot - name) : 0;
	return 1;
}

static int
add_item(ProtobufCRegistry *r, Kind kind, const char *name, void *item)
{
	const char *key;
	size_t ns_len, klen, at;
	ProtobufCRegistryNamespace *ns;
	Table *tables[3];
	int found, i;

	if (!split_name(r, name, kind, &key, &ns_len))
		return 0;
	klen = strlen(key);
	/* a name is used once per namespace, by a message, an enum or a service:
	 * look for it before making anything */
	ns = namespace_walk(r, name, ns_len, 0);
	if (ns != NULL) {
		tables[K_MESSAGE] = &ns->messages;
		tables[K_ENUM] = &ns->enums;
		tables[K_SERVICE] = &ns->services;
		for (i = 0; i < 3; i++) {
			size_t j = table_search(tables[i], key, klen, &found);

			if (!found)
				continue;
			if (i == (int) kind && tables[i]->entries[j].item == item)
				return 1;		/* already there */
			if (i == (int) kind)
				set_error(r, "the %s name \"%s\" is used by another descriptor",
					  kind_name(kind), name);
			else
				set_error(r, "the name \"%s\" is used by a %s, so not by a %s",
					  name, kind_name((Kind) i), kind_name(kind));
			return 0;
		}
	} else {
		ns = namespace_walk(r, name, ns_len, 1);
		if (ns == NULL)
			return 0;
	}
	{
		Table *mine = kind == K_MESSAGE ? &ns->messages
			      : kind == K_ENUM ? &ns->enums : &ns->services;

		at = table_search(mine, key, klen, &found);
		return table_insert(r, mine, at, key, item);
	}
}

protobuf_c_boolean
protobuf_c_registry_add_message(ProtobufCRegistry *r,
				const ProtobufCMessageDescriptor *d)
{
	return d != NULL && add_item(r, K_MESSAGE, d->name, (void *) d);
}

protobuf_c_boolean
protobuf_c_registry_add_enum(ProtobufCRegistry *r, const ProtobufCEnumDescriptor *d)
{
	return d != NULL && add_item(r, K_ENUM, d->name, (void *) d);
}

protobuf_c_boolean
protobuf_c_registry_add_service(ProtobufCRegistry *r,
				const ProtobufCSvcDescriptor *d)
{
	return d != NULL && add_item(r, K_SERVICE, d->service->name, (void *) d);
}

protobuf_c_boolean
protobuf_c_registry_add_message_deep(ProtobufCRegistry *r,
				     const ProtobufCMessageDescriptor *d)
{
	unsigned i;

	if (d == NULL)
		return 0;
	/* a message that is already there has been walked: that ends cycles */
	if (d->name != NULL &&
	    protobuf_c_registry_find_message(r, d->name) == d)
		return 1;
	if (!protobuf_c_registry_add_message(r, d))
		return 0;
	for (i = 0; i < d->n_fields; i++) {
		const ProtobufCFieldDescriptor *f = d->fields + i;

		if (f->type == PROTOBUF_C_TYPE_MESSAGE && f->descriptor != NULL) {
			if (!protobuf_c_registry_add_message_deep(r, f->descriptor))
				return 0;
		} else if (f->type == PROTOBUF_C_TYPE_ENUM && f->descriptor != NULL) {
			if (!protobuf_c_registry_add_enum(r, f->descriptor))
				return 0;
		}
	}
	return 1;
}

protobuf_c_boolean
protobuf_c_registry_add_service_deep(ProtobufCRegistry *r,
				     const ProtobufCSvcDescriptor *d)
{
	unsigned i;

	if (!protobuf_c_registry_add_service(r, d))
		return 0;
	for (i = 0; i < d->service->n_methods; i++) {
		if (d->service->methods[i].input != NULL &&
		    !protobuf_c_registry_add_message_deep(r, d->service->methods[i].input))
			return 0;
		if (d->service->methods[i].output != NULL &&
		    !protobuf_c_registry_add_message_deep(r, d->service->methods[i].output))
			return 0;
	}
	return 1;
}

/* ---- manifests ---- */

typedef struct {
	const char *name;
	Kind kind;
	const void *item;
} ManifestItem;

static int
cmp_manifest_item(const void *a, const void *b)
{
	const ManifestItem *x = a, *y = b;
	int c = strcmp(x->name, y->name);

	if (c != 0)
		return c;
	if (x->kind != y->kind)
		return x->kind < y->kind ? -1 : 1;
	return x->item < y->item ? -1 : x->item > y->item;
}

/* The list `which` (0 messages, 1 enums, 2 services) of a manifest, if its
 * structure is big enough to have it. */
static size_t
manifest_list(const ProtobufCManifest *m, int which, const void *const **items)
{
	size_t need = which == 0 ? offsetof(ProtobufCManifest, messages) + sizeof m->messages
		      : which == 1 ? offsetof(ProtobufCManifest, enums) + sizeof m->enums
				   : offsetof(ProtobufCManifest, services) + sizeof m->services;

	*items = NULL;
	if (m->struct_size < need)
		return 0;
	switch (which) {
	case 0: *items = (const void *const *) m->messages; return m->n_messages;
	case 1: *items = (const void *const *) m->enums; return m->n_enums;
	default: *items = (const void *const *) m->services; return m->n_services;
	}
}

protobuf_c_boolean
protobuf_c_registry_add_manifests(ProtobufCRegistry *r, size_t n_manifests,
				  const ProtobufCManifest *const *manifests)
{
	size_t total = 0, m, i, n_items = 0;
	ManifestItem *items;
	int which;

	for (m = 0; m < n_manifests; m++) {
		if (manifests[m] == NULL) {
			set_error(r, "a manifest is NULL");
			return 0;
		}
		for (which = 0; which < 3; which++) {
			const void *const *list;

			total += manifest_list(manifests[m], which, &list);
		}
	}
	if (total == 0)
		return 1;
	items = r_alloc(r, total * sizeof *items);
	if (items == NULL) {
		set_error(r, "out of memory");
		return 0;
	}
	/* look at all the names before adding any */
	for (m = 0; m < n_manifests; m++)
		for (which = 0; which < 3; which++) {
			const void *const *list;
			size_t n = manifest_list(manifests[m], which, &list);

			for (i = 0; i < n; i++) {
				const char *name;
				const char *key;
				size_t ns_len;

				if (list[i] == NULL) {
					set_error(r, "a manifest has a NULL descriptor");
					goto refused;
				}
				name = which == 0 ? ((const ProtobufCMessageDescriptor *) list[i])->name
				       : which == 1 ? ((const ProtobufCEnumDescriptor *) list[i])->name
						    : ((const ProtobufCSvcDescriptor *) list[i])->service->name;
				if (!split_name(r, name, (Kind) which, &key, &ns_len))
					goto refused;
				items[n_items].name = name;
				items[n_items].kind = (Kind) which;
				items[n_items].item = list[i];
				n_items++;
			}
		}
	qsort(items, n_items, sizeof *items, cmp_manifest_item);
	for (i = 0; i < n_items; i++) {
		const void *have[3];
		int k;

		if (i > 0 && strcmp(items[i].name, items[i - 1].name) == 0 &&
		    !(items[i].kind == items[i - 1].kind && items[i].item == items[i - 1].item)) {
			set_error(r, "the name \"%s\" is used by two descriptors of the manifests",
				  items[i].name);
			goto refused;
		}
		/* and in the registry, where a descriptor of this very kind may be */
		have[K_MESSAGE] = protobuf_c_registry_find_message(r, items[i].name);
		have[K_ENUM] = protobuf_c_registry_find_enum(r, items[i].name);
		have[K_SERVICE] = protobuf_c_registry_find_service(r, items[i].name);
		for (k = 0; k < 3; k++)
			if (have[k] != NULL && !(k == (int) items[i].kind && have[k] == items[i].item)) {
				set_error(r, "the name \"%s\" is already used in the registry",
					  items[i].name);
				goto refused;
			}
	}
	for (i = 0; i < n_items; i++)
		if (!add_item(r, items[i].kind, items[i].name, (void *) items[i].item)) {
			r_free(r, items);
			return 0;		/* out of memory */
		}
	r_free(r, items);
	return 1;
refused:
	r_free(r, items);
	return 0;
}

protobuf_c_boolean
protobuf_c_registry_add_manifest(ProtobufCRegistry *r, const ProtobufCManifest *m)
{
	return protobuf_c_registry_add_manifests(r, 1, &m);
}

const char *
protobuf_c_registry_error(const ProtobufCRegistry *r)
{
	return r->error;
}

/* ---- lookup ---- */

/* Find `name` ("a.b.C", maybe with a leading '.') in the table of the kind
 * of the namespace "a.b". */
static void *
find_qualified(const ProtobufCRegistry *r, const char *name, Kind kind)
{
	const char *dot;
	ProtobufCRegistryNamespace *ns;
	const Table *t;

	if (name == NULL)
		return NULL;
	if (name[0] == '.')
		name++;
	dot = strrchr(name, '.');
	ns = namespace_walk((ProtobufCRegistry *) r, name,
			    dot != NULL ? (size_t) (dot - name) : 0, 0);
	if (ns == NULL)
		return NULL;
	t = kind == K_MESSAGE ? &ns->messages : kind == K_ENUM ? &ns->enums
								: &ns->services;
	name = dot != NULL ? dot + 1 : name;
	return table_find(t, name, strlen(name));
}

const ProtobufCMessageDescriptor *
protobuf_c_registry_find_message(const ProtobufCRegistry *r, const char *name)
{
	return find_qualified(r, name, K_MESSAGE);
}

const ProtobufCMessageDescriptor *
protobuf_c_registry_json_resolve(void *registry, const char *type_name)
{
	return registry != NULL ?
	       protobuf_c_registry_find_message(registry, type_name) : NULL;
}

const ProtobufCEnumDescriptor *
protobuf_c_registry_find_enum(const ProtobufCRegistry *r, const char *name)
{
	return find_qualified(r, name, K_ENUM);
}

const ProtobufCSvcDescriptor *
protobuf_c_registry_find_service(const ProtobufCRegistry *r, const char *name)
{
	return find_qualified(r, name, K_SERVICE);
}

ProtobufCRegistryNamespace *
protobuf_c_registry_find_namespace(const ProtobufCRegistry *r, const char *name)
{
	if (name == NULL)
		return NULL;
	if (name[0] == '.')
		name++;
	return namespace_walk((ProtobufCRegistry *) r, name, strlen(name), 0);
}

ProtobufCRegistryNamespace *
protobuf_c_registry_root(const ProtobufCRegistry *r)
{
	return r->root;
}

/* ---- namespaces ---- */

const char *
protobuf_c_registry_namespace_name(const ProtobufCRegistryNamespace *ns)
{
	return ns->name;
}

const char *
protobuf_c_registry_namespace_full_name(const ProtobufCRegistryNamespace *ns)
{
	return ns->full_name;
}

ProtobufCRegistryNamespace *
protobuf_c_registry_namespace_parent(const ProtobufCRegistryNamespace *ns)
{
	return ns->parent;
}

size_t
protobuf_c_registry_namespace_n_namespaces(const ProtobufCRegistryNamespace *ns)
{
	return ns->namespaces.n;
}

ProtobufCRegistryNamespace *
protobuf_c_registry_namespace_namespace(const ProtobufCRegistryNamespace *ns, size_t i)
{
	return i < ns->namespaces.n ? ns->namespaces.entries[i].item : NULL;
}

size_t
protobuf_c_registry_namespace_n_messages(const ProtobufCRegistryNamespace *ns)
{
	return ns->messages.n;
}

const ProtobufCMessageDescriptor *
protobuf_c_registry_namespace_message(const ProtobufCRegistryNamespace *ns, size_t i)
{
	return i < ns->messages.n ? ns->messages.entries[i].item : NULL;
}

size_t
protobuf_c_registry_namespace_n_enums(const ProtobufCRegistryNamespace *ns)
{
	return ns->enums.n;
}

const ProtobufCEnumDescriptor *
protobuf_c_registry_namespace_enum(const ProtobufCRegistryNamespace *ns, size_t i)
{
	return i < ns->enums.n ? ns->enums.entries[i].item : NULL;
}

size_t
protobuf_c_registry_namespace_n_services(const ProtobufCRegistryNamespace *ns)
{
	return ns->services.n;
}

const ProtobufCSvcDescriptor *
protobuf_c_registry_namespace_service(const ProtobufCRegistryNamespace *ns, size_t i)
{
	return i < ns->services.n ? ns->services.entries[i].item : NULL;
}

ProtobufCRegistryNamespace *
protobuf_c_registry_namespace_find_namespace(const ProtobufCRegistryNamespace *ns,
					     const char *name)
{
	return name != NULL ? table_find(&ns->namespaces, name, strlen(name)) : NULL;
}

const ProtobufCMessageDescriptor *
protobuf_c_registry_namespace_find_message(const ProtobufCRegistryNamespace *ns,
					   const char *name)
{
	return name != NULL ? table_find(&ns->messages, name, strlen(name)) : NULL;
}

const ProtobufCEnumDescriptor *
protobuf_c_registry_namespace_find_enum(const ProtobufCRegistryNamespace *ns,
					const char *name)
{
	return name != NULL ? table_find(&ns->enums, name, strlen(name)) : NULL;
}

const ProtobufCSvcDescriptor *
protobuf_c_registry_namespace_find_service(const ProtobufCRegistryNamespace *ns,
					   const char *name)
{
	return name != NULL ? table_find(&ns->services, name, strlen(name)) : NULL;
}

/* ---- iterating ---- */

typedef union {
	ProtobufCRegistryMessageFn message;
	ProtobufCRegistryEnumFn enumeration;
	ProtobufCRegistryServiceFn service;
} Callback;

static protobuf_c_boolean
foreach_in(const ProtobufCRegistryNamespace *ns, Kind kind, Callback fn, void *data)
{
	const Table *t = kind == K_MESSAGE ? &ns->messages
			 : kind == K_ENUM ? &ns->enums : &ns->services;
	size_t i;

	for (i = 0; i < t->n; i++) {
		void *item = t->entries[i].item;
		protobuf_c_boolean go;

		if (kind == K_MESSAGE)
			go = fn.message(item, data);
		else if (kind == K_ENUM)
			go = fn.enumeration(item, data);
		else
			go = fn.service(item, data);
		if (!go)
			return 0;
	}
	for (i = 0; i < ns->namespaces.n; i++)
		if (!foreach_in(ns->namespaces.entries[i].item, kind, fn, data))
			return 0;
	return 1;
}

protobuf_c_boolean
protobuf_c_registry_namespace_foreach_message(const ProtobufCRegistryNamespace *ns,
					      ProtobufCRegistryMessageFn fn,
					      void *user_data)
{
	Callback cb;

	cb.message = fn;
	return foreach_in(ns, K_MESSAGE, cb, user_data);
}

protobuf_c_boolean
protobuf_c_registry_namespace_foreach_enum(const ProtobufCRegistryNamespace *ns,
					   ProtobufCRegistryEnumFn fn, void *user_data)
{
	Callback cb;

	cb.enumeration = fn;
	return foreach_in(ns, K_ENUM, cb, user_data);
}

protobuf_c_boolean
protobuf_c_registry_namespace_foreach_service(const ProtobufCRegistryNamespace *ns,
					      ProtobufCRegistryServiceFn fn,
					      void *user_data)
{
	Callback cb;

	cb.service = fn;
	return foreach_in(ns, K_SERVICE, cb, user_data);
}
