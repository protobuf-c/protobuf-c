/*
 * descriptor.proto messages (DescriptorProto, FileDescriptorSet...) made from
 * protobuf-c's runtime descriptors. See protobuf-c-registry.h for the public
 * API.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "google/protobuf/descriptor.pb-c.h"

#include "protobuf-c-registry.h"

/* ------------------------------------------------------------------ */
/* An arena: everything of one result, or of the work of making it. */

typedef union Block {
	union Block *next;
	long double align_ld;
	long long align_ll;
} Block;

typedef struct {
	ProtobufCAllocator *allocator;	/* NULL: malloc */
	Block *blocks;
	int failed;
} Arena;

/* Zeroed memory. On failure `failed` is set and NULL returned. */
static void *
arena_alloc(Arena *a, size_t size)
{
	Block *b;

	if (a->failed || size > (size_t) -1 - sizeof(Block)) {
		a->failed = 1;
		return NULL;
	}
	if (a->allocator != NULL)
		b = a->allocator->alloc(a->allocator->allocator_data,
					sizeof(Block) + size);
	else
		b = malloc(sizeof(Block) + size);
	if (b == NULL) {
		a->failed = 1;
		return NULL;
	}
	memset(b + 1, 0, size);
	b->next = a->blocks;
	a->blocks = b;
	return b + 1;
}

static void
arena_clear(Arena *a)
{
	Block *b = a->blocks;

	while (b != NULL) {
		Block *next = b->next;

		if (a->allocator != NULL)
			a->allocator->free(a->allocator->allocator_data, b);
		else
			free(b);
		b = next;
	}
	a->blocks = NULL;
}

static char *
arena_strndup(Arena *a, const char *s, size_t n)
{
	char *rv = arena_alloc(a, n + 1);

	if (rv != NULL)
		memcpy(rv, s, n);
	return rv;
}

static char *
arena_strdup(Arena *a, const char *s)
{
	return arena_strndup(a, s, strlen(s));
}

static char *
arena_concat(Arena *a, const char *s1, const char *s2, const char *s3)
{
	size_t n1 = strlen(s1), n2 = strlen(s2), n3 = strlen(s3);
	char *rv = arena_alloc(a, n1 + n2 + n3 + 1);

	if (rv != NULL) {
		memcpy(rv, s1, n1);
		memcpy(rv + n1, s2, n2);
		memcpy(rv + n1 + n2, s3, n3);
	}
	return rv;
}

/* What precedes the root message of a result. */
typedef union {
	Arena arena;
	long double align_ld;
	long long align_ll;
} Result;

static void *
result_new(Arena *a, size_t root_size)
{
	Result *r = arena_alloc(a, sizeof(Result) + root_size);

	return r == NULL ? NULL : r + 1;
}

/* Give the arena to the result, or drop both if something failed. */
static void *
result_finish(Arena *a, void *root)
{
	if (a->failed || root == NULL) {
		arena_clear(a);
		return NULL;
	}
	((Result *) root - 1)->arena = *a;
	return root;
}

void
protobuf_c_descriptor_proto_free(void *result)
{
	Arena a;

	if (result == NULL)
		return;
	a = ((Result *) result - 1)->arena;
	arena_clear(&a);
}

/* ------------------------------------------------------------------ */
/* The types and services to describe */

typedef enum {
	NODE_PLACEHOLDER,	/* a message we only know the name of */
	NODE_MESSAGE,
	NODE_ENUM,
	NODE_SERVICE
} NodeKind;

typedef enum { SYNTAX_UNKNOWN, SYNTAX_PROTO3, SYNTAX_PROTO2 } Syntax;

typedef struct Node Node;
struct Node {
	NodeKind kind;
	const void *desc;
	const char *full_name;
	const char *package;	/* "" for none */
	const char *short_name;
	Node *parent;
	Node *first_child, *last_child, *next_sibling;
	Node *hash_next;
	Node *next;		/* in the order of discovery */
	size_t unit;		/* top level nodes only */
	int is_map_entry;
};

#define N_BUCKETS 256

typedef struct {
	Arena *scratch;
	Node *buckets[N_BUCKETS];
	Node *first, *last;
} Types;

static unsigned
hash_name(const char *s)
{
	unsigned h = 5381;

	while (*s != 0)
		h = h * 33 + (unsigned char) *s++;
	return h % N_BUCKETS;
}

static Node *
types_find(Types *t, const char *full_name)
{
	Node *n;

	for (n = t->buckets[hash_name(full_name)]; n != NULL; n = n->hash_next)
		if (strcmp(n->full_name, full_name) == 0)
			return n;
	return NULL;
}

static Node *
types_new_node(Types *t, NodeKind kind, const void *desc,
	       const char *full_name, const char *package)
{
	Node *n = arena_alloc(t->scratch, sizeof *n);
	const char *dot;
	unsigned h;

	if (n == NULL)
		return NULL;
	n->kind = kind;
	n->desc = desc;
	n->full_name = full_name;
	n->package = package;
	dot = strrchr(full_name, '.');
	n->short_name = dot != NULL ? dot + 1 : full_name;
	h = hash_name(full_name);
	n->hash_next = t->buckets[h];
	t->buckets[h] = n;
	if (t->last != NULL)
		t->last->next = n;
	else
		t->first = n;
	t->last = n;
	return n;
}

/* Add a type or service, unless there is one of the name already. */
static void
types_add(Types *t, NodeKind kind, const void *desc, const char *full_name,
	  const char *package)
{
	if (full_name == NULL) {
		t->scratch->failed = 1;	/* CODE_SIZE */
		return;
	}
	if (types_find(t, full_name) == NULL)
		types_new_node(t, kind, desc, full_name,
			       package != NULL ? package : "");
}

static void
types_add_message(Types *t, const ProtobufCMessageDescriptor *d)
{
	types_add(t, NODE_MESSAGE, d, d->name, d->package_name);
}

static void
types_add_enum(Types *t, const ProtobufCEnumDescriptor *d)
{
	types_add(t, NODE_ENUM, d, d->name, d->package_name);
}

/* Add what the nodes refer to; the list grows as it is walked. */
static void
types_close(Types *t)
{
	Node *n;
	unsigned i;

	for (n = t->first; n != NULL && !t->scratch->failed; n = n->next) {
		if (n->kind == NODE_MESSAGE) {
			const ProtobufCMessageDescriptor *d = n->desc;

			for (i = 0; i < d->n_fields; i++) {
				const ProtobufCFieldDescriptor *f = &d->fields[i];

				if (f->type == PROTOBUF_C_TYPE_MESSAGE)
					types_add_message(t, f->descriptor);
				else if (f->type == PROTOBUF_C_TYPE_ENUM)
					types_add_enum(t, f->descriptor);
			}
		} else if (n->kind == NODE_SERVICE) {
			const ProtobufCSvcDescriptor *d = n->desc;

			for (i = 0; i < d->service->n_methods; i++) {
				types_add_message(t, d->service->methods[i].input);
				types_add_message(t, d->service->methods[i].output);
			}
		}
	}
}

static void
node_add_child(Node *parent, Node *child)
{
	child->parent = parent;
	if (parent->last_child != NULL)
		parent->last_child->next_sibling = child;
	else
		parent->first_child = child;
	parent->last_child = child;
}

/* Find the parent of every nested type, from the names. */
static void
types_nest(Types *t)
{
	Node *n;

	for (n = t->first; n != NULL && !t->scratch->failed; n = n->next) {
		size_t plen = strlen(n->package);
		const char *rel, *dot;
		char *parent_name;
		Node *p;

		if (n->kind == NODE_SERVICE)
			continue;
		rel = n->full_name;
		if (plen > 0 && strncmp(rel, n->package, plen) == 0 &&
		    rel[plen] == '.')
			rel += plen + 1;
		if (strchr(rel, '.') == NULL)
			continue;
		dot = strrchr(n->full_name, '.');
		parent_name = arena_strndup(t->scratch, n->full_name,
					    dot - n->full_name);
		if (parent_name == NULL)
			return;
		p = types_find(t, parent_name);
		if (p == NULL)	/* appended, so it is nested in its turn */
			p = types_new_node(t, NODE_PLACEHOLDER, NULL,
					   parent_name, n->package);
		if (p != NULL &&
		    (p->kind == NODE_MESSAGE || p->kind == NODE_PLACEHOLDER))
			node_add_child(p, n);
	}
	for (n = t->first; n != NULL; n = n->next) {
		const ProtobufCMessageDescriptor *d;
		unsigned i;

		if (n->kind != NODE_MESSAGE)
			continue;
		d = n->desc;
		for (i = 0; i < d->n_fields; i++) {
			const ProtobufCFieldDescriptor *f = &d->fields[i];

			if ((f->flags & PROTOBUF_C_FIELD_FLAG_MAP) != 0 &&
			    f->type == PROTOBUF_C_TYPE_MESSAGE) {
				const ProtobufCMessageDescriptor *e = f->descriptor;
				Node *en = types_find(t, e->name);

				if (en != NULL)
					en->is_map_entry = 1;
			}
		}
	}
}

/* ------------------------------------------------------------------ */
/* Syntax */

/* What a type says about its syntax; proto2 evidence wins. */
static Syntax
type_evidence(const Node *n)
{
	int p2 = 0, p3 = 0;
	unsigned i;

	if (n->kind == NODE_MESSAGE) {
		const ProtobufCMessageDescriptor *d = n->desc;

		if (d->features != NULL) {
			if (d->features->json_format ==
			    PROTOBUF_C_JSON_FORMAT_LEGACY_BEST_EFFORT)
				p2 = 1;
			else
				p3 = 1;
		}
		for (i = 0; i < d->n_fields; i++) {
			const ProtobufCFieldDescriptor *f = &d->fields[i];

			if (f->label == PROTOBUF_C_LABEL_REQUIRED)
				p2 = 1;
			else if (f->label == PROTOBUF_C_LABEL_NONE)
				p3 = 1;
			else if (f->default_value != NULL)
				p2 = 1;
			if (f->features != NULL &&
			    f->features->message_encoding ==
			    PROTOBUF_C_MESSAGE_ENCODING_DELIMITED)
				p2 = 1;
		}
	} else if (n->kind == NODE_ENUM) {
		const ProtobufCEnumDescriptor *d = n->desc;
		int has_zero = 0;

		for (i = 0; i < d->n_values; i++)
			if (d->values[i].value == 0)
				has_zero = 1;
		if (!has_zero)
			p2 = 1;	/* proto3 needs one */
		else if (d->features != NULL) {
			if (d->features->enum_type == PROTOBUF_C_ENUM_TYPE_CLOSED)
				p2 = 1;
			else
				p3 = 1;
		}
	}
	return p2 ? SYNTAX_PROTO2 : p3 ? SYNTAX_PROTO3 : SYNTAX_UNKNOWN;
}

/* ------------------------------------------------------------------ */
/* Graphs: strongly connected components (Tarjan). Components are numbered so
 * that a component comes after every component it has an edge to. */

typedef struct Edge Edge;
struct Edge {
	size_t to;
	Edge *next;
};

typedef struct {
	size_t n;
	Edge **edges;
	size_t *index, *low, *comp, *stack;
	size_t next_index, n_stack, n_comps;
} Graph;

static int
graph_init(Graph *g, Arena *a, size_t n)
{
	size_t alloc = n > 0 ? n : 1;

	memset(g, 0, sizeof *g);
	g->n = n;
	g->edges = arena_alloc(a, alloc * sizeof *g->edges);
	g->index = arena_alloc(a, alloc * sizeof(size_t));
	g->low = arena_alloc(a, alloc * sizeof(size_t));
	g->comp = arena_alloc(a, alloc * sizeof(size_t));
	g->stack = arena_alloc(a, alloc * sizeof(size_t));
	return !a->failed;
}

static void
graph_add_edge(Graph *g, Arena *a, size_t from, size_t to)
{
	Edge *e;

	if (from == to || a->failed)
		return;
	for (e = g->edges[from]; e != NULL; e = e->next)
		if (e->to == to)
			return;
	e = arena_alloc(a, sizeof *e);
	if (e == NULL)
		return;
	e->to = to;
	e->next = g->edges[from];
	g->edges[from] = e;
}

static void
graph_visit(Graph *g, size_t v)
{
	Edge *e;

	g->index[v] = g->low[v] = ++g->next_index;	/* 0: not visited */
	g->comp[v] = (size_t) -1;
	g->stack[g->n_stack++] = v;
	for (e = g->edges[v]; e != NULL; e = e->next) {
		if (g->index[e->to] == 0) {
			graph_visit(g, e->to);
			if (g->low[e->to] < g->low[v])
				g->low[v] = g->low[e->to];
		} else if (g->comp[e->to] == (size_t) -1 &&
			   g->index[e->to] < g->low[v]) {
			g->low[v] = g->index[e->to];
		}
	}
	if (g->low[v] == g->index[v]) {
		size_t w;

		do {
			w = g->stack[--g->n_stack];
			g->comp[w] = g->n_comps;
		} while (w != v);
		g->n_comps++;
	}
}

static void
graph_components(Graph *g)
{
	size_t v;

	for (v = 0; v < g->n; v++)
		if (g->index[v] == 0)
			graph_visit(g, v);
}

/* ------------------------------------------------------------------ */
/* Making the messages */

static char *
dotted(Arena *a, const char *full_name)
{
	return arena_concat(a, ".", full_name, "");
}

/* lowerCamelCase, as protoc computes the json_name */
static char *
default_json_name(Arena *a, const char *name)
{
	char *rv = arena_alloc(a, strlen(name) + 1), *out = rv;
	int upper = 0;

	if (rv == NULL)
		return NULL;
	for (; *name != 0; name++) {
		if (*name == '_') {
			upper = 1;
			continue;
		}
		*out++ = upper && *name >= 'a' && *name <= 'z'
			? *name - 'a' + 'A' : *name;
		upper = 0;
	}
	return rv;
}

static char *
c_escape(Arena *a, const uint8_t *data, size_t len)
{
	char *rv, *out;
	size_t i;

	if (len > ((size_t) -1 - 1) / 4) {
		a->failed = 1;
		return NULL;
	}
	rv = out = arena_alloc(a, len * 4 + 1);
	if (rv == NULL)
		return NULL;
	for (i = 0; i < len; i++) {
		uint8_t c = data[i];

		switch (c) {
		case '\n': *out++ = '\\'; *out++ = 'n'; break;
		case '\r': *out++ = '\\'; *out++ = 'r'; break;
		case '\t': *out++ = '\\'; *out++ = 't'; break;
		case '"': case '\'': case '\\':
			*out++ = '\\';
			*out++ = (char) c;
			break;
		default:
			if (c >= 0x20 && c < 0x7f)
				*out++ = (char) c;
			else
				out += snprintf(out, 5, "\\%03o", c);
		}
	}
	return rv;
}

static char *
format_float(Arena *a, double v, int digits)
{
	char buf[48];
	char *comma;

	if (isnan(v))
		return arena_strdup(a, "nan");
	if (isinf(v))
		return arena_strdup(a, v > 0 ? "inf" : "-inf");
	/* the shortest that reads back as the same value */
	{
		int p;

		for (p = 1; p <= digits; p++) {
			snprintf(buf, sizeof buf, "%.*g", p, v);
			if (digits == 9 ? strtof(buf, NULL) == (float) v
					: strtod(buf, NULL) == v)
				break;
		}
	}
	comma = strchr(buf, ',');	/* the locale's decimal point */
	if (comma != NULL)
		*comma = '.';
	return arena_strdup(a, buf);
}

static char *
format_default(Arena *a, const ProtobufCFieldDescriptor *f)
{
	const void *v = f->default_value;
	char buf[32];
	unsigned i;

	switch (f->type) {
	case PROTOBUF_C_TYPE_INT32:
	case PROTOBUF_C_TYPE_SINT32:
	case PROTOBUF_C_TYPE_SFIXED32:
		snprintf(buf, sizeof buf, "%ld", (long) *(const int32_t *) v);
		break;
	case PROTOBUF_C_TYPE_UINT32:
	case PROTOBUF_C_TYPE_FIXED32:
		snprintf(buf, sizeof buf, "%lu",
			 (unsigned long) *(const uint32_t *) v);
		break;
	case PROTOBUF_C_TYPE_INT64:
	case PROTOBUF_C_TYPE_SINT64:
	case PROTOBUF_C_TYPE_SFIXED64:
		snprintf(buf, sizeof buf, "%lld",
			 (long long) *(const int64_t *) v);
		break;
	case PROTOBUF_C_TYPE_UINT64:
	case PROTOBUF_C_TYPE_FIXED64:
		snprintf(buf, sizeof buf, "%llu",
			 (unsigned long long) *(const uint64_t *) v);
		break;
	case PROTOBUF_C_TYPE_BOOL:
		return arena_strdup(a, *(const protobuf_c_boolean *) v
				    ? "true" : "false");
	case PROTOBUF_C_TYPE_FLOAT:
		return format_float(a, *(const float *) v, 9);
	case PROTOBUF_C_TYPE_DOUBLE:
		return format_float(a, *(const double *) v, 17);
	case PROTOBUF_C_TYPE_STRING:
		if ((f->flags & PROTOBUF_C_FIELD_FLAG_REPRESENTED_AS_BINARY_DATA) != 0) {
			const ProtobufCBinaryData *bd = v;

			return arena_strndup(a, (const char *) bd->data, bd->len);
		}
		return arena_strdup(a, v);
	case PROTOBUF_C_TYPE_BYTES: {
		const ProtobufCBinaryData *bd = v;

		return c_escape(a, bd->data, bd->len);
	}
	case PROTOBUF_C_TYPE_ENUM: {
		const ProtobufCEnumDescriptor *e = f->descriptor;

		for (i = 0; i < e->n_values; i++)
			if (e->values[i].value == *(const int *) v)
				return arena_strdup(a, e->values[i].name);
		return NULL;
	}
	default:
		return NULL;
	}
	return arena_strdup(a, buf);
}

static int
is_packable(ProtobufCType type)
{
	return type != PROTOBUF_C_TYPE_STRING &&
	       type != PROTOBUF_C_TYPE_BYTES &&
	       type != PROTOBUF_C_TYPE_MESSAGE;
}

static Google__Protobuf__FieldDescriptorProto__Type
field_type(const ProtobufCFieldDescriptor *f)
{
	/* indexed by ProtobufCType */
	static const int types[] = {
		[PROTOBUF_C_TYPE_INT32] = 5,
		[PROTOBUF_C_TYPE_SINT32] = 17,
		[PROTOBUF_C_TYPE_SFIXED32] = 15,
		[PROTOBUF_C_TYPE_INT64] = 3,
		[PROTOBUF_C_TYPE_SINT64] = 18,
		[PROTOBUF_C_TYPE_SFIXED64] = 16,
		[PROTOBUF_C_TYPE_UINT32] = 13,
		[PROTOBUF_C_TYPE_FIXED32] = 7,
		[PROTOBUF_C_TYPE_UINT64] = 4,
		[PROTOBUF_C_TYPE_FIXED64] = 6,
		[PROTOBUF_C_TYPE_FLOAT] = 2,
		[PROTOBUF_C_TYPE_DOUBLE] = 1,
		[PROTOBUF_C_TYPE_BOOL] = 8,
		[PROTOBUF_C_TYPE_ENUM] = 14,
		[PROTOBUF_C_TYPE_STRING] = 9,
		[PROTOBUF_C_TYPE_BYTES] = 12,
		[PROTOBUF_C_TYPE_MESSAGE] = 11,
	};

	if (f->type == PROTOBUF_C_TYPE_MESSAGE && f->features != NULL &&
	    f->features->message_encoding ==
	    PROTOBUF_C_MESSAGE_ENCODING_DELIMITED)
		return (Google__Protobuf__FieldDescriptorProto__Type) 10; /* group */
	return (Google__Protobuf__FieldDescriptorProto__Type) types[f->type];
}

static Google__Protobuf__FieldDescriptorProto *
make_field(Arena *a, const ProtobufCFieldDescriptor *f, Syntax syntax)
{
	Google__Protobuf__FieldDescriptorProto *p = arena_alloc(a, sizeof *p);

	if (p == NULL)
		return NULL;
	if (f->name == NULL) {
		a->failed = 1;
		return NULL;
	}
	google__protobuf__field_descriptor_proto__init(p);
	p->name = arena_strdup(a, f->name);
	p->has_number = 1;
	p->number = (int32_t) f->id;
	p->has_label = 1;
	p->label = (Google__Protobuf__FieldDescriptorProto__Label)
		(f->label == PROTOBUF_C_LABEL_REPEATED ? 3 :
		 f->label == PROTOBUF_C_LABEL_REQUIRED && syntax == SYNTAX_PROTO2
		 ? 2 : 1);
	p->has_type = 1;
	p->type = field_type(f);
	if (f->type == PROTOBUF_C_TYPE_MESSAGE) {
		const ProtobufCMessageDescriptor *d = f->descriptor;

		p->type_name = dotted(a, d->name);
	} else if (f->type == PROTOBUF_C_TYPE_ENUM) {
		const ProtobufCEnumDescriptor *d = f->descriptor;

		p->type_name = dotted(a, d->name);
	}
	p->json_name = f->json_name != NULL ? arena_strdup(a, f->json_name)
					    : default_json_name(a, f->name);
	/* proto3 has no defaults (implicit strings carry an empty one) */
	if (f->default_value != NULL && syntax == SYNTAX_PROTO2 &&
	    f->label != PROTOBUF_C_LABEL_NONE &&
	    f->label != PROTOBUF_C_LABEL_REPEATED)
		p->default_value = format_default(a, f);
	{
		int packed = (f->flags & PROTOBUF_C_FIELD_FLAG_PACKED) != 0;
		int deprecated = (f->flags & PROTOBUF_C_FIELD_FLAG_DEPRECATED) != 0;
		/* the option is needed where it differs from the syntax's way */
		int say_packed = f->label == PROTOBUF_C_LABEL_REPEATED &&
			is_packable(f->type) &&
			packed != (syntax == SYNTAX_PROTO3);

		if (say_packed || deprecated) {
			Google__Protobuf__FieldOptions *o = arena_alloc(a, sizeof *o);

			if (o == NULL)
				return NULL;
			google__protobuf__field_options__init(o);
			if (say_packed) {
				o->has_packed = 1;
				o->packed = packed;
			}
			if (deprecated) {
				o->has_deprecated = 1;
				o->deprecated = 1;
			}
			p->options = o;
		}
	}
	return p;
}

/* Is `name` a field of the message, or one of the first n oneofs? */
static int
member_name_taken(const Google__Protobuf__DescriptorProto *m, const char *name)
{
	size_t i;

	for (i = 0; i < m->n_field; i++)
		if (strcmp(m->field[i]->name, name) == 0)
			return 1;
	for (i = 0; i < m->n_oneof_decl; i++)
		if (strcmp(m->oneof_decl[i]->name, name) == 0)
			return 1;
	return 0;
}

static int32_t
add_oneof(Arena *a, Google__Protobuf__DescriptorProto *m, const char *prefix,
	  const char *field_name)
{
	Google__Protobuf__OneofDescriptorProto *o = arena_alloc(a, sizeof *o);
	char *name = arena_concat(a, prefix, field_name, "");

	while (name != NULL && member_name_taken(m, name))
		name = arena_concat(a, name, "_", "");
	if (o == NULL || name == NULL)
		return 0;
	google__protobuf__oneof_descriptor_proto__init(o);
	o->name = name;
	m->oneof_decl[m->n_oneof_decl] = o;
	return (int32_t) m->n_oneof_decl++;
}

/* The fields and oneofs of a message. */
static void
fill_fields(Arena *a, Google__Protobuf__DescriptorProto *m,
	    const ProtobufCMessageDescriptor *d, Syntax syntax)
{
	size_t n = d->n_fields;
	unsigned i, j;

	if (n == 0)
		return;
	m->field = arena_alloc(a, n * sizeof *m->field);
	m->oneof_decl = arena_alloc(a, n * sizeof *m->oneof_decl);
	if (a->failed)
		return;
	for (i = 0; i < n; i++) {
		m->field[i] = make_field(a, &d->fields[i], syntax);
		if (m->field[i] == NULL)
			return;
		m->n_field++;
	}
	/* the members of a oneof share the offset of its case */
	for (i = 0; i < n; i++) {
		const ProtobufCFieldDescriptor *f = &d->fields[i];
		int32_t index;

		if ((f->flags & PROTOBUF_C_FIELD_FLAG_ONEOF) == 0 ||
		    m->field[i]->has_oneof_index)
			continue;
		index = add_oneof(a, m, "oneof_", f->name);
		if (a->failed)
			return;
		for (j = i; j < n; j++) {
			const ProtobufCFieldDescriptor *g = &d->fields[j];

			if ((g->flags & PROTOBUF_C_FIELD_FLAG_ONEOF) != 0 &&
			    g->quantifier_offset == f->quantifier_offset) {
				m->field[j]->has_oneof_index = 1;
				m->field[j]->oneof_index = index;
			}
		}
	}
	/* proto3 `optional`: a oneof of its own, after the real ones */
	if (syntax != SYNTAX_PROTO3)
		return;
	for (i = 0; i < n; i++) {
		const ProtobufCFieldDescriptor *f = &d->fields[i];
		int32_t index;

		if (f->label != PROTOBUF_C_LABEL_OPTIONAL ||
		    f->type == PROTOBUF_C_TYPE_MESSAGE ||
		    (f->flags & PROTOBUF_C_FIELD_FLAG_ONEOF) != 0)
			continue;
		index = add_oneof(a, m, "_", f->name);
		if (a->failed)
			return;
		m->field[i]->has_oneof_index = 1;
		m->field[i]->oneof_index = index;
		m->field[i]->has_proto3_optional = 1;
		m->field[i]->proto3_optional = 1;
	}
}

static Google__Protobuf__EnumDescriptorProto *
fill_enum(Arena *a, Google__Protobuf__EnumDescriptorProto *p,
	  const ProtobufCEnumDescriptor *d)
{
	size_t n, i;
	int pass, aliases = 0;

	google__protobuf__enum_descriptor_proto__init(p);
	if (d->short_name == NULL) {
		a->failed = 1;
		return NULL;
	}
	p->name = arena_strdup(a, d->short_name);
	n = d->n_value_names;
	p->value = arena_alloc(a, (n ? n : 1) * sizeof *p->value);
	if (p->value == NULL)
		return NULL;
	/* zero first (proto3 requires it), then by value */
	for (pass = 0; pass < 2; pass++) {
		unsigned v;

		for (v = 0; v < d->n_values; v++) {
			int number = d->values[v].value, count = 0;

			if ((number == 0) != (pass == 0))
				continue;
			for (i = 0; i < n; i++) {
				Google__Protobuf__EnumValueDescriptorProto *ev;

				if (d->values_by_name[i].index != v)
					continue;
				ev = arena_alloc(a, sizeof *ev);
				if (ev == NULL)
					return NULL;
				google__protobuf__enum_value_descriptor_proto__init(ev);
				ev->name = arena_strdup(a, d->values_by_name[i].name);
				ev->has_number = 1;
				ev->number = number;
				p->value[p->n_value++] = ev;
				if (++count > 1)
					aliases = 1;
			}
		}
	}
	if (aliases) {
		Google__Protobuf__EnumOptions *o = arena_alloc(a, sizeof *o);

		if (o == NULL)
			return NULL;
		google__protobuf__enum_options__init(o);
		o->has_allow_alias = 1;
		o->allow_alias = 1;
		p->options = o;
	}
	return p;
}

static Google__Protobuf__ServiceDescriptorProto *
fill_service(Arena *a, Google__Protobuf__ServiceDescriptorProto *p,
	     const ProtobufCSvcDescriptor *d)
{
	unsigned i;

	google__protobuf__service_descriptor_proto__init(p);
	if (d->service->short_name == NULL) {
		a->failed = 1;
		return NULL;
	}
	p->name = arena_strdup(a, d->service->short_name);
	p->method = arena_alloc(a, (d->service->n_methods ? d->service->n_methods : 1) *
				sizeof *p->method);
	if (p->method == NULL)
		return NULL;
	for (i = 0; i < d->service->n_methods; i++) {
		const ProtobufCMethodDescriptor *m = &d->service->methods[i];
		unsigned flags = protobuf_c_svc_descriptor_method_flags(d, i);
		Google__Protobuf__MethodDescriptorProto *mp = arena_alloc(a, sizeof *mp);

		if (mp == NULL)
			return NULL;
		if (m->name == NULL || m->input->name == NULL ||
		    m->output->name == NULL) {
			a->failed = 1;
			return NULL;
		}
		google__protobuf__method_descriptor_proto__init(mp);
		mp->name = arena_strdup(a, m->name);
		mp->input_type = dotted(a, m->input->name);
		mp->output_type = dotted(a, m->output->name);
		if ((flags & PROTOBUF_C_METHOD_INPUT_STREAMING) != 0) {
			mp->has_client_streaming = 1;
			mp->client_streaming = 1;
		}
		if ((flags & PROTOBUF_C_METHOD_OUTPUT_STREAMING) != 0) {
			mp->has_server_streaming = 1;
			mp->server_streaming = 1;
		}
		p->method[p->n_method++] = mp;
	}
	return p;
}

static Google__Protobuf__DescriptorProto *
set_map_entry(Arena *a, Google__Protobuf__DescriptorProto *p)
{
	Google__Protobuf__MessageOptions *o = arena_alloc(a, sizeof *o);

	if (o == NULL)
		return NULL;
	google__protobuf__message_options__init(o);
	o->has_map_entry = 1;
	o->map_entry = 1;
	p->options = o;
	return p;
}

/* A message and the types that are nested in it. */
static Google__Protobuf__DescriptorProto *
make_message(Arena *a, const Node *n, Syntax syntax)
{
	Google__Protobuf__DescriptorProto *p = arena_alloc(a, sizeof *p);
	size_t n_messages = 0, n_enums = 0;
	const Node *c;

	if (p == NULL)
		return NULL;
	google__protobuf__descriptor_proto__init(p);
	p->name = arena_strdup(a, n->short_name);
	if (n->kind == NODE_MESSAGE)
		fill_fields(a, p, n->desc, syntax);
	if (n->is_map_entry)
		set_map_entry(a, p);
	for (c = n->first_child; c != NULL; c = c->next_sibling) {
		if (c->kind == NODE_ENUM)
			n_enums++;
		else
			n_messages++;
	}
	if (n_messages > 0)
		p->nested_type = arena_alloc(a, n_messages * sizeof *p->nested_type);
	if (n_enums > 0)
		p->enum_type = arena_alloc(a, n_enums * sizeof *p->enum_type);
	for (c = n->first_child; c != NULL && !a->failed; c = c->next_sibling) {
		if (c->kind == NODE_ENUM) {
			Google__Protobuf__EnumDescriptorProto *e = arena_alloc(a, sizeof *e);

			if (e != NULL && fill_enum(a, e, c->desc) != NULL)
				p->enum_type[p->n_enum_type++] = e;
		} else {
			Google__Protobuf__DescriptorProto *m = make_message(a, c, syntax);

			if (m != NULL)
				p->nested_type[p->n_nested_type++] = m;
		}
	}
	return a->failed ? NULL : p;
}

/* ------------------------------------------------------------------ */
/* The single ones */

Google__Protobuf__DescriptorProto *
protobuf_c_descriptor_proto_new(const ProtobufCMessageDescriptor *message,
				      ProtobufCAllocator *allocator)
{
	Arena a = { allocator, NULL, 0 };
	Google__Protobuf__DescriptorProto *p;
	size_t n_maps = 0;
	Syntax syntax;
	Node node;
	unsigned i;

	if (message->name == NULL)
		return NULL;
	memset(&node, 0, sizeof node);
	node.kind = NODE_MESSAGE;
	node.desc = message;
	syntax = type_evidence(&node);
	if (syntax == SYNTAX_UNKNOWN)
		syntax = SYNTAX_PROTO2;
	p = result_new(&a, sizeof *p);
	if (p == NULL)
		return result_finish(&a, NULL);
	google__protobuf__descriptor_proto__init(p);
	p->name = arena_strdup(&a, message->short_name);
	fill_fields(&a, p, message, syntax);
	for (i = 0; i < message->n_fields; i++)
		if ((message->fields[i].flags & PROTOBUF_C_FIELD_FLAG_MAP) != 0)
			n_maps++;
	if (n_maps > 0)
		p->nested_type = arena_alloc(&a, n_maps * sizeof *p->nested_type);
	for (i = 0; i < message->n_fields && !a.failed; i++) {
		const ProtobufCFieldDescriptor *f = &message->fields[i];
		const ProtobufCMessageDescriptor *entry = f->descriptor;
		Google__Protobuf__DescriptorProto *e;

		if ((f->flags & PROTOBUF_C_FIELD_FLAG_MAP) == 0)
			continue;
		memset(&node, 0, sizeof node);
		node.kind = NODE_MESSAGE;
		node.desc = entry;
		node.short_name = entry->short_name;
		node.is_map_entry = 1;
		e = make_message(&a, &node, syntax);
		if (e != NULL)
			p->nested_type[p->n_nested_type++] = e;
	}
	return result_finish(&a, p);
}

Google__Protobuf__EnumDescriptorProto *
protobuf_c_enum_descriptor_proto_new(
	const ProtobufCEnumDescriptor *enum_descriptor,
	ProtobufCAllocator *allocator)
{
	Arena a = { allocator, NULL, 0 };
	Google__Protobuf__EnumDescriptorProto *p = result_new(&a, sizeof *p);

	if (p != NULL)
		fill_enum(&a, p, enum_descriptor);
	return result_finish(&a, p);
}

Google__Protobuf__ServiceDescriptorProto *
protobuf_c_service_descriptor_proto_new(
	const ProtobufCSvcDescriptor *service,
	ProtobufCAllocator *allocator)
{
	Arena a = { allocator, NULL, 0 };
	Google__Protobuf__ServiceDescriptorProto *p = result_new(&a, sizeof *p);

	if (p != NULL)
		fill_service(&a, p, service);
	return result_finish(&a, p);
}

/* ------------------------------------------------------------------ */
/* Files */

/* A top level type or service, with what is nested in it. */
typedef struct {
	Node *node;
	Syntax syntax;
	size_t group;		/* package and syntax */
	size_t file;
} Unit;

typedef struct {
	const char *package;
	Syntax syntax;
	const char *split_name;	/* of the first unit, if the group was split */
	size_t unit_comp;	/* if split; else (size_t) -1 */
	size_t group;
	const char *name;
} File;

static size_t
unit_of(const Types *t, const char *full_name)
{
	Node *n = types_find((Types *) t, full_name);

	while (n->parent != NULL)
		n = n->parent;
	return n->unit;
}

/* The edges from a unit's types, nested ones included. */
static void
add_unit_edges(Graph *g, Arena *a, const Types *t, size_t unit, const Node *n)
{
	const Node *c;
	unsigned i;

	if (n->kind == NODE_MESSAGE) {
		const ProtobufCMessageDescriptor *d = n->desc;

		for (i = 0; i < d->n_fields; i++) {
			const ProtobufCFieldDescriptor *f = &d->fields[i];

			if (f->type == PROTOBUF_C_TYPE_MESSAGE) {
				const ProtobufCMessageDescriptor *m = f->descriptor;

				graph_add_edge(g, a, unit, unit_of(t, m->name));
			} else if (f->type == PROTOBUF_C_TYPE_ENUM) {
				const ProtobufCEnumDescriptor *e = f->descriptor;

				graph_add_edge(g, a, unit, unit_of(t, e->name));
			}
		}
	} else if (n->kind == NODE_SERVICE) {
		const ProtobufCSvcDescriptor *d = n->desc;

		for (i = 0; i < d->service->n_methods; i++) {
			graph_add_edge(g, a, unit,
				       unit_of(t, d->service->methods[i].input->name));
			graph_add_edge(g, a, unit,
				       unit_of(t, d->service->methods[i].output->name));
		}
	}
	for (c = n->first_child; c != NULL; c = c->next_sibling)
		add_unit_edges(g, a, t, unit, c);
}

static Syntax
combine(Syntax a, Syntax b)
{
	return a > b ? a : b;	/* proto2 over proto3 over unknown */
}

static Syntax
subtree_evidence(const Node *n)
{
	Syntax s = type_evidence(n);
	const Node *c;

	for (c = n->first_child; c != NULL; c = c->next_sibling)
		s = combine(s, subtree_evidence(c));
	return s;
}

/* Decide the syntax of every unit. Units that refer to each other must agree;
 * a unit that says nothing goes with the rest of its package. */
static void
choose_syntax(Unit *units, size_t n_units, const Graph *ug, Arena *a)
{
	Syntax *of_comp = arena_alloc(a, (ug->n_comps + 1) * sizeof *of_comp);
	size_t i, j;

	if (of_comp == NULL)
		return;
	for (i = 0; i < n_units; i++)
		of_comp[ug->comp[i]] = combine(of_comp[ug->comp[i]],
					       subtree_evidence(units[i].node));
	for (i = 0; i < n_units; i++)
		units[i].syntax = of_comp[ug->comp[i]];
	for (i = 0; i < n_units; i++) {
		if (of_comp[ug->comp[i]] != SYNTAX_UNKNOWN)
			continue;
		of_comp[ug->comp[i]] = SYNTAX_PROTO2;
		for (j = 0; j < n_units; j++)
			if (units[j].syntax == SYNTAX_PROTO3 &&
			    strcmp(units[j].node->package,
				   units[i].node->package) == 0)
				of_comp[ug->comp[i]] = SYNTAX_PROTO3;
	}
	for (i = 0; i < n_units; i++)
		units[i].syntax = of_comp[ug->comp[i]];
}

static char *
file_name(Arena *a, const File *f, size_t index)
{
	const char *syntax = f->syntax == SYNTAX_PROTO3 ? "p3" : "p2";
	char *name = arena_concat(a, "protobuf_c/",
				  f->package[0] ? f->package : "_", "/");
	char number[24];

	if (name == NULL)
		return NULL;
	name = arena_concat(a, name, syntax, "");
	if (name != NULL && f->split_name != NULL) {
		snprintf(number, sizeof number, "-%lu-", (unsigned long) index);
		name = arena_concat(a, name, number, f->split_name);
	}
	return name == NULL ? NULL : arena_concat(a, name, ".proto", "");
}

static Google__Protobuf__FileDescriptorProto *
make_file(Arena *a, const File *files, size_t file, const Graph *fg,
	  const Unit *units, size_t n_units)
{
	const File *f = &files[file];
	Google__Protobuf__FileDescriptorProto *p = arena_alloc(a, sizeof *p);
	size_t n = n_units > 0 ? n_units : 1, i;
	Edge *e;

	if (p == NULL)
		return NULL;
	google__protobuf__file_descriptor_proto__init(p);
	p->name = arena_strdup(a, f->name);
	if (f->package[0] != 0)
		p->package = arena_strdup(a, f->package);
	if (f->syntax == SYNTAX_PROTO3)
		p->syntax = arena_strdup(a, "proto3");
	p->dependency = arena_alloc(a, (fg->n ? fg->n : 1) * sizeof(char *));
	p->message_type = arena_alloc(a, n * sizeof *p->message_type);
	p->enum_type = arena_alloc(a, n * sizeof *p->enum_type);
	p->service = arena_alloc(a, n * sizeof *p->service);
	if (a->failed)
		return NULL;
	for (e = fg->edges[file]; e != NULL; e = e->next)
		p->dependency[p->n_dependency++] =
			arena_strdup(a, files[e->to].name);
	for (i = 0; i < n_units && !a->failed; i++) {
		const Node *node = units[i].node;

		if (units[i].file != file)
			continue;
		if (node->kind == NODE_SERVICE) {
			Google__Protobuf__ServiceDescriptorProto *s =
				arena_alloc(a, sizeof *s);

			if (s != NULL && fill_service(a, s, node->desc) != NULL)
				p->service[p->n_service++] = s;
		} else if (node->kind == NODE_ENUM) {
			Google__Protobuf__EnumDescriptorProto *en =
				arena_alloc(a, sizeof *en);

			if (en != NULL && fill_enum(a, en, node->desc) != NULL)
				p->enum_type[p->n_enum_type++] = en;
		} else {
			Google__Protobuf__DescriptorProto *m =
				make_message(a, node, f->syntax);

			if (m != NULL)
				p->message_type[p->n_message_type++] = m;
		}
	}
	return a->failed ? NULL : p;
}

/* Assign the units to files, and write the files into the set, dependencies
 * first. `a` holds the result, `s` the work. */
static void
build_files(Arena *a, Arena *s, const Types *t, Unit *units, size_t n_units,
	    Google__Protobuf__FileDescriptorSet *set)
{
	size_t alloc = n_units ? n_units : 1;
	Graph ug, gg, fg;
	File *files, *groups;
	size_t *group_comp_size, *order;
	size_t n_groups = 0, n_files = 0, i, j;

	if (!graph_init(&ug, s, n_units))
		return;
	for (i = 0; i < n_units; i++)
		add_unit_edges(&ug, s, t, i, units[i].node);
	graph_components(&ug);
	choose_syntax(units, n_units, &ug, s);

	/* a group for every package and syntax */
	groups = arena_alloc(s, alloc * sizeof *groups);
	if (s->failed)
		return;
	for (i = 0; i < n_units; i++) {
		for (j = 0; j < n_groups; j++)
			if (groups[j].syntax == units[i].syntax &&
			    strcmp(groups[j].package,
				   units[i].node->package) == 0)
				break;
		if (j == n_groups) {
			groups[j].package = units[i].node->package;
			groups[j].syntax = units[i].syntax;
			n_groups++;
		}
		units[i].group = j;
	}
	if (!graph_init(&gg, s, n_groups))
		return;
	for (i = 0; i < n_units; i++) {
		Edge *e;

		for (e = ug.edges[i]; e != NULL; e = e->next)
			graph_add_edge(&gg, s, units[i].group, units[e->to].group);
	}
	graph_components(&gg);
	group_comp_size = arena_alloc(s, (n_groups + 1) * sizeof(size_t));
	files = arena_alloc(s, alloc * sizeof *files);
	if (s->failed)
		return;
	for (i = 0; i < n_groups; i++)
		group_comp_size[gg.comp[i]]++;

	/* one file for a group, unless it is in a cycle of imports */
	for (i = 0; i < n_units; i++) {
		size_t g = units[i].group;
		size_t uc = group_comp_size[gg.comp[g]] > 1 ? ug.comp[i]
							    : (size_t) -1;

		for (j = 0; j < n_files; j++)
			if (files[j].group == g && files[j].unit_comp == uc)
				break;
		if (j == n_files) {
			files[j] = groups[g];
			files[j].group = g;
			files[j].unit_comp = uc;
			files[j].split_name = uc == (size_t) -1
				? NULL : units[i].node->short_name;
			files[j].name = file_name(s, &files[j], j);
			n_files++;
		}
		units[i].file = j;
	}
	if (s->failed || !graph_init(&fg, s, n_files))
		return;
	for (i = 0; i < n_units; i++) {
		Edge *e;

		for (e = ug.edges[i]; e != NULL; e = e->next)
			graph_add_edge(&fg, s, units[i].file, units[e->to].file);
	}
	/* there are no cycles now: every component is one file, and they are
	 * numbered with the imported ones first */
	graph_components(&fg);
	order = arena_alloc(s, (n_files + 1) * sizeof(size_t));
	set->file = arena_alloc(a, (n_files ? n_files : 1) * sizeof *set->file);
	if (s->failed || a->failed)
		return;
	for (i = 0; i < n_files; i++)
		order[fg.comp[i]] = i;
	for (i = 0; i < fg.n_comps; i++) {
		set->file[set->n_file] = make_file(a, files, order[i], &fg,
						   units, n_units);
		if (set->file[set->n_file] == NULL)
			return;
		set->n_file++;
	}
}

Google__Protobuf__FileDescriptorSet *
protobuf_c_file_descriptor_set_new(
	const ProtobufCDescriptorList *list,
	ProtobufCAllocator *allocator)
{
	Arena a = { allocator, NULL, 0 };
	Arena s = { allocator, NULL, 0 };
	Google__Protobuf__FileDescriptorSet *set;
	Types *t;
	Unit *units = NULL;
	size_t n_units = 0, i;
	Node *n;

	set = result_new(&a, sizeof *set);
	t = arena_alloc(&s, sizeof *t);
	if (set == NULL || t == NULL)
		goto done;
	google__protobuf__file_descriptor_set__init(set);
	t->scratch = &s;
	for (i = 0; i < list->n_services; i++) {
		const ProtobufCSvcDescriptor *d = list->services[i];

		types_add(t, NODE_SERVICE, d, d->service->name, d->service->package);
	}
	for (i = 0; i < list->n_messages; i++)
		types_add_message(t, list->messages[i]);
	for (i = 0; i < list->n_enums; i++)
		types_add_enum(t, list->enums[i]);
	types_close(t);
	if (!s.failed)
		types_nest(t);
	if (s.failed)
		goto done;

	for (n = t->first; n != NULL; n = n->next)
		if (n->parent == NULL)
			n->unit = n_units++;
	units = arena_alloc(&s, (n_units ? n_units : 1) * sizeof *units);
	if (units == NULL)
		goto done;
	for (n = t->first; n != NULL; n = n->next)
		if (n->parent == NULL)
			units[n->unit].node = n;
	build_files(&a, &s, t, units, n_units, set);

done:
	if (s.failed)
		a.failed = 1;
	arena_clear(&s);
	return result_finish(&a, set);
}
