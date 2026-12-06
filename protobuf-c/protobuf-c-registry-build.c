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
 * The builder of the registry's descriptors: see
 * protobuf-c-registry-build.h.
 */

#include <errno.h>
#include <limits.h>
#include <locale.h>
#include <math.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "protobuf-c-registry.h"
#include "protobuf-c-registry-internal.h"
#include "protobuf-c-registry-build.h"

/* ------------------------------------------------------------------ */
/* the arena and the tree */

static void *
arena_alloc(Arena *ar, size_t n)
{
	Chunk *c = ar->chunks;
	void *p;

	n = (n + 15) & ~(size_t) 15;
	if (n == 0)
		n = 16;
	if (c == NULL || c->cap - c->used < n) {
		size_t cap = n > ARENA_CHUNK ? n : ARENA_CHUNK;
		Chunk *nc = ar->a->alloc(ar->a->allocator_data, 32 + cap);

		if (nc == NULL)
			return NULL;
		nc->next = c;
		nc->cap = cap;
		nc->used = 0;
		ar->chunks = c = nc;
	}
	p = (char *) c + 32 + c->used;
	c->used += n;
	memset(p, 0, n);
	return p;
}

/* Frees the arena and everything in it. */
static void
arena_destroy(void *data)
{
	Arena *ar = data;
	ProtobufCAllocator *a = ar->a;
	Chunk *c = ar->chunks;

	while (c != NULL) {
		Chunk *next = c->next;

		a->free(a->allocator_data, c);
		c = next;
	}
	a->free(a->allocator_data, ar);
}

void
pc_reg__fail(Parser *P, ErrorCode code, Pos pos, const char *fmt, ...)
{
	va_list ap;

	P->code = code;
	P->epos = pos;
	va_start(ap, fmt);
	vsnprintf(P->emsg, sizeof P->emsg, fmt, ap);
	va_end(ap);
	longjmp(P->jb, 1);
}

void *
pc_reg__pnew(Parser *P, size_t n)
{
	void *p = arena_alloc(P->arena, n);

	if (p == NULL) {
		Pos pos = { P->at, P->line, P->col };

		fail(P, PROTOBUF_C_REGISTRY_ERROR_NOMEM, pos, "out of memory");
	}
	return p;
}

char *
pc_reg__pstrndup(Parser *P, const char *s, size_t n)
{
	char *p = pnew(P, n + 1);

	memcpy(p, s, n);
	return p;
}

char *
pc_reg__pstrdup(Parser *P, const char *s)
{
	return pstrndup(P, s, strlen(s));
}

char *
pc_reg__pjoin(Parser *P, const char *a, const char *b)
{
	size_t la = strlen(a), lb = strlen(b);
	char *p;

	if (la == 0)
		return pstrndup(P, b, lb);
	p = pnew(P, la + 1 + lb + 1);
	memcpy(p, a, la);
	p[la] = '.';
	memcpy(p + la + 1, b, lb);
	return p;
}

char *
pc_reg__camel(Parser *P, const char *name)
{
	char *out = pnew(P, strlen(name) + 1);
	size_t n = 0;
	int up = 1;

	for (; *name != '\0'; name++) {
		if (*name == '_') {
			up = 1;
		} else if (up) {
			out[n++] = (*name >= 'a' && *name <= 'z') ? (char) (*name - 'a' + 'A') : *name;
			up = 0;
		} else {
			out[n++] = *name;
		}
	}
	out[n] = '\0';
	return out;
}

Message *
pc_reg__new_message(Parser *P, Message *parent, const char *name, Pos pos)
{
	Message *m = pnew(P, sizeof *m);

	m->parent = parent;
	m->name = name;
	m->pos = pos;
	m->fields_tail = &m->fields;
	m->oneofs_tail = &m->oneofs;
	m->ranges_tail = &m->reserved_ranges;
	m->names_tail = &m->reserved_names;
	if (parent != NULL)
		m->file = parent->file;
	*P->messages_tail = m;
	P->messages_tail = &m->next_all;
	P->n_messages++;
	return m;
}

void
pc_reg__add_field(Message *m, Field *f)
{
	f->owner = m;
	*m->fields_tail = f;
	m->fields_tail = &f->next;
	m->n_fields++;
}

double
pc_reg__text_to_double(const char *t, size_t n)
{
	char buf[128], *tmp = buf, *end;
	const char *point = localeconv()->decimal_point;
	size_t i;
	double d;

	if (n >= sizeof buf)
		return INFINITY;
	for (i = 0; i < n; i++)
		tmp[i] = (t[i] == '.' && point[0] != '\0') ? point[0] : t[i];
	tmp[n] = '\0';
	d = strtod(tmp, &end);
	return d;
}

Enum *
pc_reg__new_enum(Parser *P, Message *parent, const char *name, Pos pos)
{
	Enum *e = pnew(P, sizeof *e);

	e->parent = parent;
	e->name = name;
	e->pos = pos;
	e->values_tail = &e->values;
	e->ranges_tail = &e->reserved_ranges;
	e->names_tail = &e->reserved_names;
	*P->enums_tail = e;
	P->enums_tail = &e->next_all;
	P->n_enums++;
	return e;
}

Service *
pc_reg__new_service(Parser *P, File *file, const char *name, Pos pos)
{
	Service *sv = pnew(P, sizeof *sv);

	sv->file = file;
	sv->name = name;
	sv->pos = pos;
	sv->methods_tail = &sv->methods;
	*P->services_tail = sv;
	P->services_tail = &sv->next_all;
	P->n_services++;
	return sv;
}

void
pc_reg__add_method(Service *sv, Method *m)
{
	*sv->methods_tail = m;
	sv->methods_tail = &m->next;
	sv->n_methods++;
}

/* The features that proto2 and proto3 stand for. */
void
pc_reg__syntax_features(ProtobufCFeatures *f, int syntax)
{
	int proto3 = syntax == 3;

	memset(f, 0, sizeof *f);
	f->struct_size = sizeof *f;
	f->field_presence = proto3 ? PROTOBUF_C_FIELD_PRESENCE_IMPLICIT
				   : PROTOBUF_C_FIELD_PRESENCE_EXPLICIT;
	f->enum_type = proto3 ? PROTOBUF_C_ENUM_TYPE_OPEN
			      : PROTOBUF_C_ENUM_TYPE_CLOSED;
	f->repeated_field_encoding =
		proto3 ? PROTOBUF_C_REPEATED_FIELD_ENCODING_PACKED
		       : PROTOBUF_C_REPEATED_FIELD_ENCODING_EXPANDED;
	f->utf8_validation = proto3 ? PROTOBUF_C_UTF8_VALIDATION_VERIFY
				    : PROTOBUF_C_UTF8_VALIDATION_NONE;
	f->message_encoding = PROTOBUF_C_MESSAGE_ENCODING_LENGTH_PREFIXED;
	f->json_format = proto3 ? PROTOBUF_C_JSON_FORMAT_ALLOW
				: PROTOBUF_C_JSON_FORMAT_LEGACY_BEST_EFFORT;
}

static int
packable(ProtobufCType t)
{
	return t != PROTOBUF_C_TYPE_STRING && t != PROTOBUF_C_TYPE_BYTES &&
	       t != PROTOBUF_C_TYPE_MESSAGE;
}

/* ------------------------------------------------------------------ */
/* symbols and names */

static uint32_t
hash_str(const char *s)
{
	uint32_t h = 2166136261u;

	for (; *s != '\0'; s++)
		h = (h ^ (unsigned char) *s) * 16777619u;
	return h;
}

static Sym *
sym_find(const SymTable *t, const char *name)
{
	size_t i;

	if (t->cap == 0)
		return NULL;
	for (i = hash_str(name) & (t->cap - 1); t->slots[i].name != NULL;
	     i = (i + 1) & (t->cap - 1))
		if (strcmp(t->slots[i].name, name) == 0)
			return &t->slots[i];
	return NULL;
}

/* The slot of `name`, made if need be. */
static Sym *
sym_slot(Parser *P, const char *name)
{
	SymTable *t = &P->syms;
	size_t i;
	Sym *s = sym_find(t, name);

	if (s != NULL)
		return s;
	if ((t->n + 1) * 2 > t->cap) {
		size_t ncap = t->cap ? t->cap * 2 : 64, k;
		Sym *ns = pnew(P, ncap * sizeof *ns);

		for (k = 0; k < t->cap; k++) {
			Sym *o = &t->slots[k];

			if (o->name == NULL)
				continue;
			for (i = hash_str(o->name) & (ncap - 1); ns[i].name != NULL;
			     i = (i + 1) & (ncap - 1))
				;
			ns[i] = *o;
		}
		t->slots = ns;
		t->cap = ncap;
	}
	for (i = hash_str(name) & (t->cap - 1); t->slots[i].name != NULL;
	     i = (i + 1) & (t->cap - 1))
		;
	t->slots[i].name = name;
	t->n++;
	return &t->slots[i];
}

/* Every dotted prefix of `full` is a namespace (a package or a message). */
static void
add_prefixes(Parser *P, const char *full)
{
	const char *dot;

	for (dot = strchr(full, '.'); dot != NULL; dot = strchr(dot + 1, '.'))
		sym_slot(P, pstrndup(P, full, (size_t) (dot - full)))->ns = 1;
}

static void
collect_symbols(Parser *P)
{
	Message *m;
	Enum *e;

	for (m = P->messages; m != NULL; m = m->next_all) {
		Sym *s;

		m->full_name = pjoin(P, m->parent != NULL ? m->parent->full_name : m->file->package,
				     m->name);
		s = sym_slot(P, m->full_name);
		if (s->msg != NULL || s->en != NULL || s->val || s->svc != NULL)
			fail(P, PROTOBUF_C_REGISTRY_ERROR_DUPLICATE, m->pos,
			     "\"%s\" is already defined", m->full_name);
		s->msg = m;
		add_prefixes(P, m->full_name);
	}
	for (e = P->enums; e != NULL; e = e->next_all) {
		Sym *s;
		const char *scope = e->parent != NULL ? e->parent->full_name : e->file->package;
		EnumValue *v;

		e->full_name = pjoin(P, scope, e->name);
		s = sym_slot(P, e->full_name);
		if (s->msg != NULL || s->en != NULL || s->val || s->svc != NULL)
			fail(P, PROTOBUF_C_REGISTRY_ERROR_DUPLICATE, e->pos,
			     "\"%s\" is already defined", e->full_name);
		s->en = e;
		add_prefixes(P, e->full_name);
		/* the values are in the scope of the enum, not in the enum */
		for (v = e->values; v != NULL; v = v->next) {
			char *vname = pjoin(P, scope, v->name);

			s = sym_slot(P, vname);
			if (s->msg != NULL || s->en != NULL || s->val || s->svc != NULL)
				fail(P, PROTOBUF_C_REGISTRY_ERROR_DUPLICATE, v->pos,
				     "\"%s\" is already defined in this scope", v->name);
			s->val = 1;
		}
	}
}

static void
collect_services(Parser *P)
{
	Service *sv;

	for (sv = P->services; sv != NULL; sv = sv->next_all) {
		Method *m, *o;
		Sym *s;

		sv->full_name = pjoin(P, sv->file->package, sv->name);
		s = sym_slot(P, sv->full_name);
		if (s->msg != NULL || s->en != NULL || s->val || s->svc != NULL ||
		    s->ns)
			fail(P, PROTOBUF_C_REGISTRY_ERROR_DUPLICATE, sv->pos,
			     "\"%s\" is already defined", sv->full_name);
		s->svc = sv;
		add_prefixes(P, sv->full_name);
		for (m = sv->methods; m != NULL; m = m->next)
			for (o = sv->methods; o != m; o = o->next)
				if (strcmp(o->name, m->name) == 0)
					fail(P, PROTOBUF_C_REGISTRY_ERROR_DUPLICATE,
					     m->pos,
					     "the method \"%s\" is defined twice",
					     m->name);
	}
}

static int
name_exists(Parser *P, const char *full)
{
	const Sym *s = sym_find(&P->syms, full);

	if (s != NULL && (s->msg != NULL || s->en != NULL || s->ns))
		return 1;
	if (P->registry != NULL)
		return protobuf_c_registry_find_message(P->registry, full) != NULL ||
		       protobuf_c_registry_find_enum(P->registry, full) != NULL ||
		       protobuf_c_registry_find_service(P->registry, full) != NULL ||
		       protobuf_c_registry_find_namespace(P->registry, full) != NULL;
	return 0;
}

/* A message or enum of that qualified name, from the text or the registry. */
static int
find_type(Parser *P, const char *full, Field *f)
{
	const Sym *s = sym_find(&P->syms, full);

	if (s != NULL && s->msg != NULL) {
		f->ptype = PROTOBUF_C_TYPE_MESSAGE;
		f->rmsg = s->msg;
		return 1;
	}
	if (s != NULL && s->en != NULL) {
		f->ptype = PROTOBUF_C_TYPE_ENUM;
		f->renum = s->en;
		return 1;
	}
	if (P->registry != NULL) {
		f->xmsg = protobuf_c_registry_find_message(P->registry, full);
		if (f->xmsg != NULL) {
			f->ptype = PROTOBUF_C_TYPE_MESSAGE;
			return 1;
		}
		f->xenum = protobuf_c_registry_find_enum(P->registry, full);
		if (f->xenum != NULL) {
			f->ptype = PROTOBUF_C_TYPE_ENUM;
			return 1;
		}
	}
	return 0;
}

/*
 * Resolve the type name of `f`, which is in the scope of message `scope`, as
 * protoc does: the first part of the name is looked for in the innermost scope
 * outwards, and the scope that has it is the one that must have the rest.
 */
static void
resolve_type(Parser *P, Field *f, const char *scope)
{
	const char *name = f->type_name;

	if (name[0] == '.') {
		if (!find_type(P, name + 1, f))
			fail(P, PROTOBUF_C_REGISTRY_ERROR_UNRESOLVED, f->pos_type,
			     "\"%s\" is not defined", name);
		return;
	} else {
		const char *dot = strchr(name, '.');
		char *first = pstrndup(P, name, dot != NULL ? (size_t) (dot - name)
							    : strlen(name));
		for (;;) {
			if (name_exists(P, pjoin(P, scope, first))) {
				if (!find_type(P, pjoin(P, scope, name), f))
					fail(P, PROTOBUF_C_REGISTRY_ERROR_UNRESOLVED,
					     f->pos_type, "\"%s\" is not a type", name);
				return;
			}
			if (scope[0] == '\0')
				break;
			{
				const char *d = strrchr(scope, '.');

				scope = d != NULL ? pstrndup(P, scope, (size_t) (d - scope)) : "";
			}
		}
		fail(P, PROTOBUF_C_REGISTRY_ERROR_UNRESOLVED, f->pos_type,
		     "\"%s\" is not defined", name);
	}
}

/* The message that a method names. */
static void
resolve_method_type(Parser *P, const Service *sv, const Method *m,
		    const char *name, Message **local,
		    const ProtobufCMessageDescriptor **known)
{
	Field f;

	memset(&f, 0, sizeof f);
	f.type_name = name;
	f.pos_type = m->pos;
	resolve_type(P, &f, sv->file->package);
	if (f.ptype != PROTOBUF_C_TYPE_MESSAGE)
		fail(P, PROTOBUF_C_REGISTRY_ERROR_UNRESOLVED, m->pos,
		     "\"%s\" is not a message", name);
	*local = f.rmsg;
	*known = f.xmsg;
}

/* The key and value of a map's entry have the features of the map. */
static void
check_map_entry(Parser *P, Field *f)
{
	Message *e = f->rmsg;
	Field *key = e->fields, *value = key != NULL ? key->next : NULL;

	if (value == NULL || value->next != NULL || key->number != 1 ||
	    value->number != 2 || f->label != L_REPEATED)
		fail(P, PROTOBUF_C_REGISTRY_ERROR_SEMANTIC, f->pos_name,
		     "\"%s\" is not a well formed map", f->name);
	f->is_map = 1;
	f->map_entry = e;
	if (f->owner->file->syntax == 0) {
		key->features.utf8_validation = f->features.utf8_validation;
		value->features.utf8_validation = f->features.utf8_validation;
	}
}

static void
resolve_all(Parser *P)
{
	Message *m;
	Service *sv;

	for (m = P->messages; m != NULL; m = m->next_all) {
		Field *f;

		for (f = m->fields; f != NULL; f = f->next) {
			if (f->is_map && f->map_entry != NULL) {
				f->ptype = PROTOBUF_C_TYPE_MESSAGE;
				f->rmsg = f->map_entry;
			} else if (!f->is_scalar) {
				/* the types of a map's entry are those of the message
				 * that declares the map */
				const Message *scope = m->is_map_entry ? m->parent : m;

				resolve_type(P, f, scope != NULL ? scope->full_name
								 : m->file->package);
				if (f->want_type != 0 &&
				    f->want_type != 1 + (int) f->ptype)
					fail(P, PROTOBUF_C_REGISTRY_ERROR_UNRESOLVED,
					     f->pos_type,
					     "\"%s\" is not the kind of type that \"%s\" says",
					     f->type_name, f->name);
				if (f->rmsg != NULL && f->rmsg->is_map_entry)
					check_map_entry(P, f);
			}
		}
	}
	for (sv = P->services; sv != NULL; sv = sv->next_all) {
		Method *mt;

		for (mt = sv->methods; mt != NULL; mt = mt->next) {
			resolve_method_type(P, sv, mt, mt->input_name,
					    &mt->rinput, &mt->xinput);
			resolve_method_type(P, sv, mt, mt->output_name,
					    &mt->routput, &mt->xoutput);
		}
	}
}

/* ------------------------------------------------------------------ */
/* checks */

static int
cmp_number(const void *a, const void *b)
{
	const Field *x = *(Field *const *) a, *y = *(Field *const *) b;

	if (x->number != y->number)
		return x->number < y->number ? -1 : 1;
	return x->pos_name.off < y->pos_name.off ? -1 : x->pos_name.off > y->pos_name.off;
}

static int
cmp_name(const void *a, const void *b)
{
	const Field *x = *(Field *const *) a, *y = *(Field *const *) b;
	int c = strcmp(x->name, y->name);

	if (c != 0)
		return c;
	return x->pos_name.off < y->pos_name.off ? -1 : x->pos_name.off > y->pos_name.off;
}

/* The default of a field, converted to what the descriptor points to. */
static void
convert_default(Parser *P, Field *f)
{
	const Const *c = &f->def;
	const char *what = "the default";

	if (f->owner->file->syntax == 3)
		fail(P, PROTOBUF_C_REGISTRY_ERROR_OPTION, c->pos,
		     "proto3 fields cannot have a default");
	if (f->label == L_IMPLICIT)
		fail(P, PROTOBUF_C_REGISTRY_ERROR_OPTION, c->pos,
		     "a field without presence cannot have a default");
	if (f->label == L_REPEATED || f->ptype == PROTOBUF_C_TYPE_MESSAGE)
		fail(P, PROTOBUF_C_REGISTRY_ERROR_OPTION, c->pos,
		     "this field cannot have a default");
	switch (f->ptype) {
	case PROTOBUF_C_TYPE_INT32:
	case PROTOBUF_C_TYPE_SINT32:
	case PROTOBUF_C_TYPE_SFIXED32: {
		int32_t v;

		if (c->kind != C_INT || (c->neg ? c->ival > 2147483648ull : c->ival > 2147483647ull))
			fail(P, PROTOBUF_C_REGISTRY_ERROR_OPTION, c->pos,
			     "%s is not an int32", what);
		v = c->neg ? (int32_t) -(int64_t) c->ival : (int32_t) c->ival;
		f->defptr = pnew(P, 4);
		memcpy(f->defptr, &v, 4);
		break;
	}
	case PROTOBUF_C_TYPE_INT64:
	case PROTOBUF_C_TYPE_SINT64:
	case PROTOBUF_C_TYPE_SFIXED64: {
		int64_t v;

		if (c->kind != C_INT ||
		    (c->neg ? c->ival > (uint64_t) INT64_MAX + 1 : c->ival > (uint64_t) INT64_MAX))
			fail(P, PROTOBUF_C_REGISTRY_ERROR_OPTION, c->pos,
			     "%s is not an int64", what);
		v = c->neg ? (c->ival == (uint64_t) INT64_MAX + 1 ? INT64_MIN
								   : -(int64_t) c->ival)
			   : (int64_t) c->ival;
		f->defptr = pnew(P, 8);
		memcpy(f->defptr, &v, 8);
		break;
	}
	case PROTOBUF_C_TYPE_UINT32:
	case PROTOBUF_C_TYPE_FIXED32: {
		uint32_t v;

		if (c->kind != C_INT || (c->neg && c->ival != 0) || c->ival > UINT32_MAX)
			fail(P, PROTOBUF_C_REGISTRY_ERROR_OPTION, c->pos,
			     "%s is not a uint32", what);
		v = (uint32_t) c->ival;
		f->defptr = pnew(P, 4);
		memcpy(f->defptr, &v, 4);
		break;
	}
	case PROTOBUF_C_TYPE_UINT64:
	case PROTOBUF_C_TYPE_FIXED64:
		if (c->kind != C_INT || (c->neg && c->ival != 0))
			fail(P, PROTOBUF_C_REGISTRY_ERROR_OPTION, c->pos,
			     "%s is not a uint64", what);
		f->defptr = pnew(P, 8);
		memcpy(f->defptr, &c->ival, 8);
		break;
	case PROTOBUF_C_TYPE_FLOAT:
	case PROTOBUF_C_TYPE_DOUBLE: {
		double d;

		if (c->kind == C_INT)
			d = (double) c->ival;
		else if (c->kind == C_FLOAT)
			d = c->fval;
		else if (c->kind == C_IDENT && strcmp(c->sval, "inf") == 0)
			d = INFINITY;
		else if (c->kind == C_IDENT && strcmp(c->sval, "nan") == 0)
			d = NAN;
		else
			fail(P, PROTOBUF_C_REGISTRY_ERROR_OPTION, c->pos,
			     "%s is not a number", what);
		if (c->neg)
			d = -d;
		if (f->ptype == PROTOBUF_C_TYPE_FLOAT) {
			float fl;

			if (d > 3.4028234663852886e38 || d < -3.4028234663852886e38)
				fail(P, PROTOBUF_C_REGISTRY_ERROR_OPTION, c->pos,
				     "%s is out of range for a float", what);
			fl = (float) d;
			f->defptr = pnew(P, sizeof fl);
			memcpy(f->defptr, &fl, sizeof fl);
		} else {
			f->defptr = pnew(P, sizeof d);
			memcpy(f->defptr, &d, sizeof d);
		}
		break;
	}
	case PROTOBUF_C_TYPE_BOOL: {
		protobuf_c_boolean b;

		if (c->kind == C_IDENT && strcmp(c->sval, "true") == 0)
			b = 1;
		else if (c->kind == C_IDENT && strcmp(c->sval, "false") == 0)
			b = 0;
		else
			fail(P, PROTOBUF_C_REGISTRY_ERROR_OPTION, c->pos,
			     "%s of a bool is true or false", what);
		f->defptr = pnew(P, sizeof b);
		memcpy(f->defptr, &b, sizeof b);
		break;
	}
	case PROTOBUF_C_TYPE_STRING:
		if (c->kind != C_STRING)
			fail(P, PROTOBUF_C_REGISTRY_ERROR_OPTION, c->pos,
			     "%s of a string is a string", what);
		f->defptr = c->sval;	/* the member is this very pointer */
		break;
	case PROTOBUF_C_TYPE_BYTES: {
		ProtobufCBinaryData *bd;

		if (c->kind != C_STRING)
			fail(P, PROTOBUF_C_REGISTRY_ERROR_OPTION, c->pos,
			     "%s of bytes is a string", what);
		bd = pnew(P, sizeof *bd);
		bd->len = c->slen;
		bd->data = (uint8_t *) c->sval;
		f->defptr = bd;
		break;
	}
	case PROTOBUF_C_TYPE_ENUM: {
		int32_t v = 0;
		int found = 0;

		if (c->kind != C_IDENT || c->neg)
			fail(P, PROTOBUF_C_REGISTRY_ERROR_OPTION, c->pos,
			     "%s of an enum is the name of a value", what);
		if (f->renum != NULL) {
			EnumValue *ev;

			for (ev = f->renum->values; ev != NULL; ev = ev->next)
				if (strcmp(ev->name, c->sval) == 0) {
					v = ev->number;
					found = 1;
					break;
				}
		} else if (f->xenum != NULL) {
			const ProtobufCEnumValue *ev =
				protobuf_c_enum_descriptor_get_value_by_name(f->xenum, c->sval);

			if (ev != NULL) {
				v = ev->value;
				found = 1;
			}
		}
		if (!found)
			fail(P, PROTOBUF_C_REGISTRY_ERROR_OPTION, c->pos,
			     "\"%s\" is not a value of the enum", c->sval);
		f->defptr = pnew(P, 4);
		memcpy(f->defptr, &v, 4);
		break;
	}
	case PROTOBUF_C_TYPE_MESSAGE:
		break;
	}
}

static int
in_ranges(const Range *r, int64_t v)
{
	for (; r != NULL; r = r->next)
		if (v >= r->lo && v <= r->hi)
			return 1;
	return 0;
}

static void
check_message(Parser *P, Message *m)
{
	Field **sorted, *f;
	size_t i, n = m->n_fields;

	if (n == 0)
		return;
	sorted = pnew(P, n * sizeof *sorted);
	for (f = m->fields, i = 0; f != NULL; f = f->next)
		sorted[i++] = f;
	qsort(sorted, n, sizeof *sorted, cmp_number);
	for (i = 1; i < n; i++)
		if (sorted[i]->number == sorted[i - 1]->number)
			fail(P, PROTOBUF_C_REGISTRY_ERROR_FIELD_NUMBER,
			     sorted[i]->pos_number,
			     "field number %u is used by \"%s\" and by \"%s\"",
			     (unsigned) sorted[i]->number, sorted[i - 1]->name,
			     sorted[i]->name);
	qsort(sorted, n, sizeof *sorted, cmp_name);
	for (i = 1; i < n; i++)
		if (strcmp(sorted[i]->name, sorted[i - 1]->name) == 0)
			fail(P, PROTOBUF_C_REGISTRY_ERROR_DUPLICATE, sorted[i]->pos_name,
			     "the field name \"%s\" is used twice in \"%s\"",
			     sorted[i]->name, m->name);
	for (f = m->fields; f != NULL; f = f->next) {
		Name *rn;

		if (in_ranges(m->reserved_ranges, f->number))
			fail(P, PROTOBUF_C_REGISTRY_ERROR_FIELD_NUMBER, f->pos_number,
			     "field number %u is reserved", (unsigned) f->number);
		for (rn = m->reserved_names; rn != NULL; rn = rn->next)
			if (strcmp(rn->name, f->name) == 0)
				fail(P, PROTOBUF_C_REGISTRY_ERROR_SEMANTIC, f->pos_name,
				     "the field name \"%s\" is reserved", f->name);
		if (f->packed_set) {
			if (f->label != L_REPEATED || !packable(f->ptype))
				fail(P, PROTOBUF_C_REGISTRY_ERROR_OPTION, f->pos_name,
				     "only repeated fields of numbers, bools and enums can be packed");
		}
		if (f->has_default)
			convert_default(P, f);
	}
}

static void
check_enum(Parser *P, Enum *e)
{
	EnumValue *v, *w;

	if (e->features.enum_type == PROTOBUF_C_ENUM_TYPE_OPEN &&
	    e->values->number != 0)
		fail(P, PROTOBUF_C_REGISTRY_ERROR_SEMANTIC, e->values->pos,
		     "the first value of an open (proto3) enum must be zero");
	for (v = e->values; v != NULL; v = v->next) {
		Name *rn;

		if (in_ranges(e->reserved_ranges, v->number))
			fail(P, PROTOBUF_C_REGISTRY_ERROR_SEMANTIC, v->pos,
			     "the number %d is reserved", (int) v->number);
		for (rn = e->reserved_names; rn != NULL; rn = rn->next)
			if (strcmp(rn->name, v->name) == 0)
				fail(P, PROTOBUF_C_REGISTRY_ERROR_SEMANTIC, v->pos,
				     "the name \"%s\" is reserved", v->name);
		if (e->allow_alias)
			continue;
		for (w = e->values; w != v; w = w->next)
			if (w->number == v->number)
				fail(P, PROTOBUF_C_REGISTRY_ERROR_SEMANTIC, v->pos,
				     "\"%s\" and \"%s\" have the same number: set allow_alias to allow it",
				     w->name, v->name);
	}
}

static void
check_all(Parser *P)
{
	Message *m;
	Enum *e;

	for (m = P->messages; m != NULL; m = m->next_all)
		check_message(P, m);
	for (e = P->enums; e != NULL; e = e->next_all)
		check_enum(P, e);
}

/* ------------------------------------------------------------------ */
/* descriptors */

/* A shared copy of `want`. */
static const ProtobufCFeatures *
get_features(Parser *P, const ProtobufCFeatures *want)
{
	ProtobufCFeatures *f;
	size_t i;

	for (i = 0; i < P->n_feats; i++)
		if (memcmp(P->feats[i], want, sizeof *want) == 0)
			return P->feats[i];
	f = pnew(P, sizeof *f);
	*f = *want;
	if (P->n_feats < sizeof P->feats / sizeof P->feats[0])
		P->feats[P->n_feats++] = f;
	return f;
}

/* The name as in generated code: each part in CamelCase, joined by "__". */
static char *
c_name_of(Parser *P, const char *full)
{
	char *out = pnew(P, strlen(full) * 2 + 1);
	size_t n = 0;
	const char *p = full;

	while (*p != '\0') {
		const char *dot = strchr(p, '.');
		size_t len = dot != NULL ? (size_t) (dot - p) : strlen(p);
		char *piece;
		size_t pl;

		if (len > 0) {
			piece = camel(P, pstrndup(P, p, len));
			pl = strlen(piece);
			if (n > 0) {
				out[n++] = '_';
				out[n++] = '_';
			}
			memcpy(out + n, piece, pl);
			n += pl;
		}
		p += len + (dot != NULL);
	}
	out[n] = '\0';
	return out;
}

/* FOO_BAR from FooBar, as generated code does for enum values. */
static char *
upper_name_of(Parser *P, const char *full)
{
	char *out = pnew(P, strlen(full) * 3 + 1);
	size_t n = 0;
	const char *p = full;

	while (*p != '\0') {
		const char *dot = strchr(p, '.');
		size_t len = dot != NULL ? (size_t) (dot - p) : strlen(p), i;
		int was_upper = 1;

		if (len > 0 && n > 0) {
			out[n++] = '_';
			out[n++] = '_';
		}
		for (i = 0; i < len; i++) {
			int c = (unsigned char) p[i];
			int is_upper = c >= 'A' && c <= 'Z';

			if (is_upper) {
				if (!was_upper)
					out[n++] = '_';
				out[n++] = (char) c;
			} else {
				out[n++] = (char) ((c >= 'a' && c <= 'z') ? c - 'a' + 'A' : c);
			}
			was_upper = is_upper;
		}
		p += len + (dot != NULL);
	}
	out[n] = '\0';
	return out;
}

static void
type_layout(ProtobufCType t, size_t *size, size_t *align)
{
	switch (t) {
	case PROTOBUF_C_TYPE_INT32: case PROTOBUF_C_TYPE_SINT32:
	case PROTOBUF_C_TYPE_SFIXED32: case PROTOBUF_C_TYPE_UINT32:
	case PROTOBUF_C_TYPE_FIXED32: case PROTOBUF_C_TYPE_ENUM:
		*size = 4;
		*align = ALIGN_OF(int32_t);
		break;
	case PROTOBUF_C_TYPE_FLOAT:
		*size = sizeof(float);
		*align = ALIGN_OF(float);
		break;
	case PROTOBUF_C_TYPE_INT64: case PROTOBUF_C_TYPE_SINT64:
	case PROTOBUF_C_TYPE_SFIXED64: case PROTOBUF_C_TYPE_UINT64:
	case PROTOBUF_C_TYPE_FIXED64:
		*size = 8;
		*align = ALIGN_OF(int64_t);
		break;
	case PROTOBUF_C_TYPE_DOUBLE:
		*size = sizeof(double);
		*align = ALIGN_OF(double);
		break;
	case PROTOBUF_C_TYPE_BOOL:
		*size = sizeof(protobuf_c_boolean);
		*align = ALIGN_OF(protobuf_c_boolean);
		break;
	case PROTOBUF_C_TYPE_STRING: case PROTOBUF_C_TYPE_MESSAGE:
		*size = sizeof(void *);
		*align = ALIGN_OF(void *);
		break;
	case PROTOBUF_C_TYPE_BYTES:
		*size = sizeof(ProtobufCBinaryData);
		*align = ALIGN_OF(ProtobufCBinaryData);
		break;
	default:
		*size = *align = 1;
	}
}

static size_t
place(size_t *off, size_t size, size_t align)
{
	size_t at = (*off + align - 1) & ~(align - 1);

	*off = at + size;
	return at;
}

/* A field's own label, as protoc-gen-c has it in the descriptor. */
static ProtobufCLabel
c_label(const Field *f)
{
	switch (f->label) {
	case L_REPEATED: return PROTOBUF_C_LABEL_REPEATED;
	case L_REQUIRED: return PROTOBUF_C_LABEL_REQUIRED;
	case L_IMPLICIT: return PROTOBUF_C_LABEL_NONE;
	default: return PROTOBUF_C_LABEL_OPTIONAL;
	}
}

/* Where the members of a message are in memory, as pack and unpack use them. */
static size_t
layout_message(Parser *P, Message *m)
{
	size_t off = sizeof(ProtobufCMessage);
	Field *f;
	Oneof *o;

	(void) P;
	for (f = m->fields; f != NULL; f = f->next) {
		size_t size, align;

		type_layout(f->ptype, &size, &align);
		if (f->oneof != NULL) {
			o = f->oneof;
			if (!o->placed) {
				size_t usize = 0, ualign = 1;
				Field *g;

				for (g = m->fields; g != NULL; g = g->next) {
					size_t gs, ga;

					if (g->oneof != o)
						continue;
					type_layout(g->ptype, &gs, &ga);
					if (gs > usize)
						usize = gs;
					if (ga > ualign)
						ualign = ga;
				}
				o->case_off = place(&off, 4, ALIGN_OF(uint32_t));
				o->union_off = place(&off, usize, ualign);
				o->placed = 1;
			}
			f->qoff = o->case_off;
			f->off = o->union_off;
		} else if (f->label == L_REPEATED) {
			f->qoff = place(&off, sizeof(size_t), ALIGN_OF(size_t));
			f->off = place(&off, sizeof(void *), ALIGN_OF(void *));
		} else {
			f->qoff = 0;
			if (f->label == L_OPTIONAL && f->ptype != PROTOBUF_C_TYPE_MESSAGE &&
			    f->ptype != PROTOBUF_C_TYPE_STRING)
				f->qoff = place(&off, sizeof(protobuf_c_boolean),
						ALIGN_OF(protobuf_c_boolean));
			f->off = place(&off, size, align);
		}
	}
	return (off + 15) & ~(size_t) 15;
}

typedef struct {
	const char *name;
	unsigned index;
} NameIndex;

static int
cmp_name_index(const void *a, const void *b)
{
	const NameIndex *x = a, *y = b;

	return strcmp(x->name, y->name);
}

static void
build_message(Parser *P, Message *m)
{
	ProtobufCMessageDescriptor *d = m->desc;
	Field **sorted, *f;
	ProtobufCFieldDescriptor *fds;
	NameIndex *names;
	ProtobufCIntRange *ranges;
	size_t n = m->n_fields, i, n_ranges = 0;
	unsigned *by_name;

	d->sizeof_message = layout_message(P, m);
	d->n_fields = (unsigned) n;
	if (n == 0) {
		ProtobufCMessageDescriptorAux *aux = pnew(P, sizeof *aux);

		aux->struct_size = sizeof *aux;
		d->aux = aux;
		return;
	}
	sorted = pnew(P, n * sizeof *sorted);
	for (f = m->fields, i = 0; f != NULL; f = f->next)
		sorted[i++] = f;
	qsort(sorted, n, sizeof *sorted, cmp_number);
	fds = pnew(P, n * sizeof *fds);
	names = pnew(P, n * sizeof *names);
	by_name = pnew(P, n * sizeof *by_name);
	ranges = pnew(P, (n + 1) * sizeof *ranges);
	for (i = 0; i < n; i++) {
		ProtobufCFieldDescriptor *fd = &fds[i];
		int packed;

		f = sorted[i];
		fd->name = f->name;
		fd->id = f->number;
		fd->label = c_label(f);
		fd->type = f->ptype;
		fd->quantifier_offset = (unsigned) f->qoff;
		fd->offset = (unsigned) f->off;
		if (f->ptype == PROTOBUF_C_TYPE_MESSAGE)
			fd->descriptor = f->rmsg != NULL ? (const void *) f->rmsg->desc
							 : (const void *) f->xmsg;
		else if (f->ptype == PROTOBUF_C_TYPE_ENUM)
			fd->descriptor = f->renum != NULL ? (const void *) f->renum->desc
							  : (const void *) f->xenum;
		/* the default: the one given, the empty string of proto3 fields
		 * without presence, or the first value of a proto2 enum */
		if (f->defptr != NULL)
			fd->default_value = f->defptr;
		else if (f->ptype == PROTOBUF_C_TYPE_STRING &&
			 (f->label == L_IMPLICIT ||
			  (m->file->syntax != 2 && f->label == L_REPEATED)))
			fd->default_value = protobuf_c_empty_string;
		else if (f->ptype == PROTOBUF_C_TYPE_ENUM && m->file->syntax != 3 &&
			 f->label != L_REPEATED) {
			int32_t *first = pnew(P, 4);

			if (f->renum != NULL)
				*first = f->renum->values->number;
			else if (f->xenum != NULL && f->xenum->n_values > 0)
				*first = f->xenum->values[0].value;
			fd->default_value = first;
		}
		packed = f->label == L_REPEATED && packable(f->ptype) &&
			 f->features.repeated_field_encoding ==
			 PROTOBUF_C_REPEATED_FIELD_ENCODING_PACKED;
		fd->flags = (packed ? PROTOBUF_C_FIELD_FLAG_PACKED : 0) |
			    (f->deprecated ? PROTOBUF_C_FIELD_FLAG_DEPRECATED : 0) |
			    (f->oneof != NULL ? PROTOBUF_C_FIELD_FLAG_ONEOF : 0) |
			    (f->is_map ? PROTOBUF_C_FIELD_FLAG_MAP : 0);
		fd->features = get_features(P, &f->features);
		/* always recorded, as generated code does */
		if (f->json_name != NULL) {
			fd->json_name = f->json_name;
		} else {
			char *lower = pstrdup(P, camel(P, f->name));

			if (lower[0] >= 'A' && lower[0] <= 'Z')
				lower[0] = (char) (lower[0] - 'A' + 'a');
			fd->json_name = lower;
		}
		names[i].name = f->name;
		names[i].index = (unsigned) i;
		if (i == 0 || f->number != sorted[i - 1]->number + 1) {
			ranges[n_ranges].start_value = (int) f->number;
			ranges[n_ranges].orig_index = (unsigned) i;
			n_ranges++;
		}
	}
	ranges[n_ranges].start_value = 0;
	ranges[n_ranges].orig_index = (unsigned) n;
	qsort(names, n, sizeof *names, cmp_name_index);
	for (i = 0; i < n; i++)
		by_name[i] = names[i].index;
	d->fields = fds;
	d->fields_sorted_by_name = by_name;
	{
		ProtobufCMessageDescriptorAux *aux = pnew(P, sizeof *aux);
		unsigned *by_json = pnew(P, n * sizeof *by_json);

		for (i = 0; i < n; i++) {
			names[i].name = fds[i].json_name;
			names[i].index = (unsigned) i;
		}
		qsort(names, n, sizeof *names, cmp_name_index);
		for (i = 0; i < n; i++)
			by_json[i] = names[i].index;
		aux->struct_size = sizeof *aux;
		aux->fields_sorted_by_json_name = by_json;
		d->aux = aux;
	}
	d->n_field_ranges = (unsigned) n_ranges;
	d->field_ranges = ranges;
}

typedef struct {
	const EnumValue *v;
	unsigned order;
} ValueOrder;

static int
cmp_value_order(const void *a, const void *b)
{
	const ValueOrder *x = a, *y = b;

	if (x->v->number != y->v->number)
		return x->v->number < y->v->number ? -1 : 1;
	return x->order < y->order ? -1 : x->order > y->order;
}

static void
build_enum(Parser *P, Enum *e)
{
	ProtobufCEnumDescriptor *d = e->desc;
	size_t n = e->n_values, i, n_unique = 0, n_ranges = 0;
	ValueOrder *ord = pnew(P, n * sizeof *ord);
	ProtobufCEnumValue *values = pnew(P, n * sizeof *values);
	ProtobufCEnumValueIndex *by_name = pnew(P, n * sizeof *by_name);
	ProtobufCIntRange *ranges = pnew(P, (n + 1) * sizeof *ranges);
	unsigned *final_of = pnew(P, n * sizeof *final_of);
	const EnumValue *v;
	char *upper = upper_name_of(P, e->full_name);

	for (v = e->values, i = 0; v != NULL; v = v->next, i++) {
		ord[i].v = v;
		ord[i].order = (unsigned) i;
	}
	qsort(ord, n, sizeof *ord, cmp_value_order);
	/* one entry per distinct number, the first one defined; aliases point to it */
	for (i = 0; i < n; i++) {
		if (i == 0 || ord[i].v->number != ord[i - 1].v->number) {
			ProtobufCEnumValue *ev = &values[n_unique];
			const char *vn = ord[i].v->name;
			char *cn = pnew(P, strlen(upper) + 2 + strlen(vn) + 1);

			snprintf(cn, strlen(upper) + 2 + strlen(vn) + 1, "%s__%s", upper, vn);
			ev->name = vn;
			ev->c_name = cn;
			ev->value = ord[i].v->number;
			if (n_unique == 0 || ev->value != values[n_unique - 1].value + 1) {
				ranges[n_ranges].start_value = ev->value;
				ranges[n_ranges].orig_index = (unsigned) n_unique;
				n_ranges++;
			}
			n_unique++;
		}
		final_of[ord[i].order] = (unsigned) (n_unique - 1);
	}
	ranges[n_ranges].start_value = 0;
	ranges[n_ranges].orig_index = (unsigned) n_unique;
	for (v = e->values, i = 0; v != NULL; v = v->next, i++) {
		by_name[i].name = v->name;
		by_name[i].index = final_of[i];
	}
	qsort(by_name, n, sizeof *by_name, cmp_name_index);
	d->n_values = (unsigned) n_unique;
	d->values = values;
	d->n_value_names = (unsigned) n;
	d->values_by_name = by_name;
	d->n_value_ranges = (unsigned) n_ranges;
	d->value_ranges = ranges;
	d->features = get_features(P, &e->features);
}

/* The descriptors of the services; those of the messages exist. */
static void
build_services(Parser *P)
{
	Service *sv;

	for (sv = P->services; sv != NULL; sv = sv->next_all) {
		ProtobufCServiceDescriptor *d = pnew(P, sizeof *d);
		ProtobufCSvcDescriptor *svc = pnew(P, sizeof *svc);
		unsigned *flags = pnew(P, (sv->n_methods + 1) * sizeof *flags);
		int any_flags = 0;
		size_t n = sv->n_methods, i;
		ProtobufCMethodDescriptor *methods = pnew(P, (n + 1) * sizeof *methods);
		NameIndex *names = pnew(P, (n + 1) * sizeof *names);
		unsigned *by_name = pnew(P, (n + 1) * sizeof *by_name);
		Method *mt;

		for (mt = sv->methods, i = 0; mt != NULL; mt = mt->next, i++) {
			methods[i].name = mt->name;
			methods[i].input = mt->rinput != NULL ? mt->rinput->desc
							      : mt->xinput;
			methods[i].output = mt->routput != NULL ? mt->routput->desc
								: mt->xoutput;
			flags[i] = (mt->client_streaming
				    ? PROTOBUF_C_METHOD_INPUT_STREAMING : 0) |
				   (mt->server_streaming
				    ? PROTOBUF_C_METHOD_OUTPUT_STREAMING : 0);
			if (flags[i] != 0)
				any_flags = 1;
			names[i].name = mt->name;
			names[i].index = (unsigned) i;
		}
		qsort(names, n, sizeof *names, cmp_name_index);
		for (i = 0; i < n; i++)
			by_name[i] = names[i].index;
		d->magic = PROTOBUF_C__SERVICE_DESCRIPTOR_MAGIC;
		d->name = sv->full_name;
		d->short_name = sv->name;
		d->c_name = c_name_of(P, sv->full_name);
		d->package = sv->file->package;
		d->n_methods = (unsigned) n;
		d->methods = methods;
		d->method_indices_by_name = by_name;
		svc->magic = PROTOBUF_C__SVC_DESCRIPTOR_MAGIC;
		svc->struct_size = sizeof *svc;
		svc->service = d;
		svc->method_flags = any_flags ? flags : NULL;
		sv->desc = d;
		sv->svc = svc;
	}
}

static void
build_all(Parser *P)
{
	Message *m;
	Enum *e;

	for (m = P->messages; m != NULL; m = m->next_all) {
		ProtobufCMessageDescriptor *d = pnew(P, sizeof *d);

		d->magic = PROTOBUF_C__MESSAGE_DESCRIPTOR_MAGIC;
		d->name = m->full_name;
		d->short_name = m->name;
		d->c_name = c_name_of(P, m->full_name);
		d->package_name = m->file->package;
		d->features = get_features(P, &m->features);
		m->desc = d;
	}
	for (e = P->enums; e != NULL; e = e->next_all) {
		ProtobufCEnumDescriptor *d = pnew(P, sizeof *d);

		d->magic = PROTOBUF_C__ENUM_DESCRIPTOR_MAGIC;
		d->name = e->full_name;
		d->short_name = e->name;
		d->c_name = c_name_of(P, e->full_name);
		d->package_name = e->file->package;
		e->desc = d;
	}
	build_services(P);
	for (m = P->messages; m != NULL; m = m->next_all)
		build_message(P, m);
	for (e = P->enums; e != NULL; e = e->next_all)
		build_enum(P, e);
	/* the initial state of a message of each type, which init copies: made
	 * by init itself from the defaults of the fields (the descriptor has
	 * no image or init function yet) */
	for (m = P->messages; m != NULL; m = m->next_all) {
		void *image = pnew(P, m->desc->sizeof_message);

		protobuf_c_message_init(m->desc, image);
		m->desc->default_instance = image;
	}
	P->built = 1;
}

/* ------------------------------------------------------------------ */
/* the same type again */

static int
same_text(const char *a, const char *b)
{
	return a != NULL && b != NULL ? strcmp(a, b) == 0 : a == b;
}

/* The JSON name of a field: older generated code leaves the derived one out. */
static const char *
json_name_of(Parser *P, const ProtobufCFieldDescriptor *f)
{
	char *lower;

	if (f->json_name != NULL)
		return f->json_name;
	lower = pstrdup(P, camel(P, f->name));
	if (lower[0] >= 'A' && lower[0] <= 'Z')
		lower[0] = (char) (lower[0] - 'A' + 'a');
	return lower;
}

static const char *
type_name_of(const ProtobufCFieldDescriptor *f)
{
	if (f->type == PROTOBUF_C_TYPE_MESSAGE)
		return ((const ProtobufCMessageDescriptor *) f->descriptor)->name;
	if (f->type == PROTOBUF_C_TYPE_ENUM)
		return ((const ProtobufCEnumDescriptor *) f->descriptor)->name;
	return "";
}

/* Is the member of field `f` the same in the two initial messages? */
static int
same_initial(const ProtobufCFieldDescriptor *fa, const void *a,
	     const ProtobufCFieldDescriptor *fb, const void *b)
{
	const void *ma = (const char *) a + fa->offset;
	const void *mb = (const char *) b + fb->offset;
	size_t size, align;

	if (fa->label == PROTOBUF_C_LABEL_REPEATED ||
	    fa->type == PROTOBUF_C_TYPE_MESSAGE ||
	    (fa->flags & PROTOBUF_C_FIELD_FLAG_ONEOF) != 0)
		return 1;
	if (fa->type == PROTOBUF_C_TYPE_STRING) {
		const char *sa = *(const char *const *) ma;
		const char *sb = *(const char *const *) mb;

		return same_text(sa, sb);
	}
	if (fa->type == PROTOBUF_C_TYPE_BYTES) {
		const ProtobufCBinaryData *ba = ma, *bb = mb;

		return ba->len == bb->len &&
		       (ba->len == 0 || memcmp(ba->data, bb->data, ba->len) == 0);
	}
	type_layout(fa->type, &size, &align);
	return memcmp(ma, mb, size) == 0;
}

/*
 * Do two descriptors of a message say the same, as far as a descriptor does?
 * (Not the layout in memory; types are compared by name, and are compared
 * themselves when they are defined again too.)
 */
static int
same_message(Parser *P, const ProtobufCMessageDescriptor *a,
	     const ProtobufCMessageDescriptor *b)
{
	void *ia, *ib;
	unsigned i, j;

	if (a->n_fields != b->n_fields)
		return 0;
	ia = pnew(P, a->sizeof_message);
	ib = pnew(P, b->sizeof_message);
	protobuf_c_message_init(a, ia);
	protobuf_c_message_init(b, ib);
	/* fields are sorted by number */
	for (i = 0; i < a->n_fields; i++) {
		const ProtobufCFieldDescriptor *fa = &a->fields[i];
		const ProtobufCFieldDescriptor *fb = &b->fields[i];
		const uint32_t flags = PROTOBUF_C_FIELD_FLAG_PACKED |
				       PROTOBUF_C_FIELD_FLAG_DEPRECATED |
				       PROTOBUF_C_FIELD_FLAG_ONEOF |
				       PROTOBUF_C_FIELD_FLAG_MAP;

		if (fa->id != fb->id || fa->label != fb->label ||
		    fa->type != fb->type ||
		    (fa->flags & flags) != (fb->flags & flags) ||
		    !same_text(fa->name, fb->name) ||
		    !same_text(json_name_of(P, fa), json_name_of(P, fb)) ||
		    !same_text(type_name_of(fa), type_name_of(fb)))
			return 0;
		if (fa->features != NULL && fb->features != NULL &&
		    (fa->features->utf8_validation !=
		     fb->features->utf8_validation ||
		     fa->features->message_encoding !=
		     fb->features->message_encoding))
			return 0;
		/* the same fields share a oneof */
		for (j = 0; j < i; j++)
			if ((fa->flags & PROTOBUF_C_FIELD_FLAG_ONEOF) != 0 &&
			    (a->fields[j].flags & PROTOBUF_C_FIELD_FLAG_ONEOF) != 0 &&
			    (a->fields[j].quantifier_offset == fa->quantifier_offset) !=
			    (b->fields[j].quantifier_offset == fb->quantifier_offset))
				return 0;
		if (!same_initial(fa, ia, fb, ib))
			return 0;
	}
	return 1;
}

static int
same_enum(const ProtobufCEnumDescriptor *a, const ProtobufCEnumDescriptor *b)
{
	unsigned i;

	if (a->n_value_names != b->n_value_names || a->n_values != b->n_values)
		return 0;
	if (a->features != NULL && b->features != NULL &&
	    a->features->enum_type != b->features->enum_type)
		return 0;
	for (i = 0; i < a->n_value_names; i++) {
		const ProtobufCEnumValueIndex *na = &a->values_by_name[i];
		const ProtobufCEnumValueIndex *nb = &b->values_by_name[i];

		if (!same_text(na->name, nb->name) ||
		    a->values[na->index].value != b->values[nb->index].value)
			return 0;
	}
	return 1;
}

static int
same_service(const ProtobufCSvcDescriptor *a,
	     const ProtobufCSvcDescriptor *b)
{
	unsigned i;

	if (a->service->n_methods != b->service->n_methods)
		return 0;
	/* the order matters: a call names a method by its index */
	for (i = 0; i < a->service->n_methods; i++) {
		const ProtobufCMethodDescriptor *ma = &a->service->methods[i];
		const ProtobufCMethodDescriptor *mb = &b->service->methods[i];

		if (!same_text(ma->name, mb->name) ||
		    protobuf_c_svc_descriptor_method_flags(a, i) !=
		    protobuf_c_svc_descriptor_method_flags(b, i) ||
		    !same_text(ma->input->name, mb->input->name) ||
		    !same_text(ma->output->name, mb->output->name))
			return 0;
	}
	return 1;
}

/* ------------------------------------------------------------------ */
/* the registry */

/*
 * `full` is being defined: is the name taken? If it is by an identical
 * definition and that is allowed, return it; any other use of it fails.
 */
static const void *
look_up(Parser *P, int kind, const char *full, const void *made, Pos pos)
{
	const ProtobufCMessageDescriptor *m =
		protobuf_c_registry_find_message(P->registry, full);
	const ProtobufCEnumDescriptor *e =
		protobuf_c_registry_find_enum(P->registry, full);
	const ProtobufCSvcDescriptor *s =
		protobuf_c_registry_find_service(P->registry, full);
	const void *found = kind == 0 ? (const void *) m
			    : kind == 1 ? (const void *) e : (const void *) s;

	if (m == NULL && e == NULL && s == NULL)
		return NULL;
	if (!P->allow_identical)
		fail(P, PROTOBUF_C_REGISTRY_ERROR_CONFLICT, pos,
		     "\"%s\" is already defined in the registry", full);
	if (found == NULL ||
	    !(kind == 0 ? same_message(P, m, made)
	      : kind == 1 ? same_enum(e, made) : same_service(s, made)))
		fail(P, PROTOBUF_C_REGISTRY_ERROR_CONFLICT, pos,
		     "\"%s\" is defined differently in the registry", full);
	return found;
}

/* Point what refers to a type we will not add at the one that is there. */
static void
redirect(Parser *P)
{
	Message *m;
	Service *sv;

	for (m = P->messages; m != NULL; m = m->next_all) {
		ProtobufCFieldDescriptor *fds =
			(ProtobufCFieldDescriptor *) m->desc->fields;
		unsigned i;

		for (i = 0; i < m->desc->n_fields; i++) {
			const void *to = NULL;
			Message *om;
			Enum *oe;

			if (fds[i].type == PROTOBUF_C_TYPE_MESSAGE) {
				for (om = P->messages; om != NULL; om = om->next_all)
					if (fds[i].descriptor == om->desc)
						to = om->existing;
			} else if (fds[i].type == PROTOBUF_C_TYPE_ENUM) {
				for (oe = P->enums; oe != NULL; oe = oe->next_all)
					if (fds[i].descriptor == oe->desc)
						to = oe->existing;
			}
			if (to != NULL)
				fds[i].descriptor = to;
		}
	}
	for (sv = P->services; sv != NULL; sv = sv->next_all) {
		ProtobufCMethodDescriptor *md =
			(ProtobufCMethodDescriptor *) sv->desc->methods;
		unsigned i;

		for (i = 0; i < sv->desc->n_methods; i++) {
			for (m = P->messages; m != NULL; m = m->next_all) {
				if (m->existing == NULL)
					continue;
				if (md[i].input == m->desc)
					md[i].input = m->existing;
				if (md[i].output == m->desc)
					md[i].output = m->existing;
			}
		}
	}
}

static void
register_all(Parser *P)
{
	Message *m;
	Enum *e;
	Service *sv;
	int any_existing = 0;

	if (P->registry == NULL)
		return;
	/* look for every conflict before anything is added */
	for (m = P->messages; m != NULL; m = m->next_all)
		if ((m->existing = look_up(P, 0, m->full_name, m->desc,
					   m->pos)) != NULL)
			any_existing = 1;
	for (e = P->enums; e != NULL; e = e->next_all)
		if ((e->existing = look_up(P, 1, e->full_name, e->desc,
					   e->pos)) != NULL)
			any_existing = 1;
	for (sv = P->services; sv != NULL; sv = sv->next_all)
		sv->existing = look_up(P, 2, sv->full_name, sv->svc, sv->pos);
	if (any_existing)
		redirect(P);
	/* the registry keeps the descriptors alive from here on */
	if (!protobuf_c_registry__adopt(P->registry, P->arena, arena_destroy)) {
		Pos pos = { 0, 1, 1 };

		fail(P, PROTOBUF_C_REGISTRY_ERROR_NOMEM, pos, "out of memory");
	}
	P->adopted = 1;
	for (m = P->messages; m != NULL; m = m->next_all)
		if (m->existing == NULL &&
		    !protobuf_c_registry_add_message(P->registry, m->desc))
			fail(P, PROTOBUF_C_REGISTRY_ERROR_NOMEM, m->pos, "%s",
			     protobuf_c_registry_error(P->registry));
	for (e = P->enums; e != NULL; e = e->next_all)
		if (e->existing == NULL &&
		    !protobuf_c_registry_add_enum(P->registry, e->desc))
			fail(P, PROTOBUF_C_REGISTRY_ERROR_NOMEM, e->pos, "%s",
			     protobuf_c_registry_error(P->registry));
	for (sv = P->services; sv != NULL; sv = sv->next_all)
		if (sv->existing == NULL &&
		    !protobuf_c_registry_add_service(P->registry, sv->svc))
			fail(P, PROTOBUF_C_REGISTRY_ERROR_NOMEM, sv->pos, "%s",
			     protobuf_c_registry_error(P->registry));
}

static void
run(Parser *P, void (*front)(Parser *P, void *arg), void *arg)
{
	front(P, arg);
	collect_symbols(P);
	collect_services(P);
	resolve_all(P);
	check_all(P);
	build_all(P);
	register_all(P);
}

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

void
protobuf_c_registry_result_clear(ProtobufCRegistryResult *r)
{
	ProtobufCAllocator *a;

	if (r == NULL)
		return;
	a = r->allocator_ != NULL ? r->allocator_ : &sys_allocator;
	if (r->messages != NULL)
		a->free(a->allocator_data, (void *) r->messages);
	if (r->enums != NULL)
		a->free(a->allocator_data, (void *) r->enums);
	if (r->services != NULL)
		a->free(a->allocator_data, (void *) r->services);
	if (r->arena_ != NULL)
		arena_destroy(r->arena_);
	memset(r, 0, sizeof *r);
}

protobuf_c_boolean
pc_reg__build(ProtobufCRegistry *registry, ProtobufCRegistryResult *result,
	      void (*front)(Parser *P, void *arg), void *arg,
	      int allow_identical)
{
	ProtobufCRegistryResult local;
	ProtobufCAllocator *a = registry != NULL ? protobuf_c_registry__allocator(registry)
						 : &sys_allocator;
	Arena *ar;
	Parser *P;
	int ok;

	if (result == NULL)
		result = &local;
	memset(result, 0, sizeof *result);
	result->allocator_ = a;
	result->line = result->column = 1;
	ar = a->alloc(a->allocator_data, sizeof *ar);
	if (ar == NULL) {
		result->code = PROTOBUF_C_REGISTRY_ERROR_NOMEM;
		snprintf(result->message, sizeof result->message, "out of memory");
		goto done;
	}
	ar->a = a;
	ar->chunks = NULL;
	P = arena_alloc(ar, sizeof *P);
	if (P == NULL) {
		arena_destroy(ar);
		result->code = PROTOBUF_C_REGISTRY_ERROR_NOMEM;
		snprintf(result->message, sizeof result->message, "out of memory");
		goto done;
	}
	P->arena = ar;
	P->registry = registry;
	P->allow_identical = allow_identical;
	P->messages_tail = &P->messages;
	P->enums_tail = &P->enums;
	P->services_tail = &P->services;

	if (setjmp(P->jb) == 0) {
		run(P, front, arg);
		ok = 1;
	} else {
		ok = 0;
	}
	if (P->built) {
		/* arrays of what was made, for the result */
		Message *m;
		Enum *e;
		Service *sv;
		size_t i;

		if (P->n_services > 0)
			result->services = a->alloc(a->allocator_data,
						    P->n_services * sizeof *result->services);

		if (P->n_messages > 0)
			result->messages = a->alloc(a->allocator_data,
						    P->n_messages * sizeof *result->messages);
		if (P->n_enums > 0)
			result->enums = a->alloc(a->allocator_data,
						 P->n_enums * sizeof *result->enums);
		if ((P->n_messages > 0 && result->messages == NULL) ||
		    (P->n_enums > 0 && result->enums == NULL) ||
		    (P->n_services > 0 && result->services == NULL)) {
			if (ok) {
				ok = 0;
				P->code = PROTOBUF_C_REGISTRY_ERROR_NOMEM;
				snprintf(P->emsg, sizeof P->emsg, "out of memory");
			}
			if (result->messages != NULL)
				a->free(a->allocator_data, (void *) result->messages);
			if (result->enums != NULL)
				a->free(a->allocator_data, (void *) result->enums);
			if (result->services != NULL)
				a->free(a->allocator_data, (void *) result->services);
			result->services = NULL;
			result->messages = NULL;
			result->enums = NULL;
		} else {
			for (m = P->messages, i = 0; m != NULL; m = m->next_all)
				((const ProtobufCMessageDescriptor **) result->messages)[i++] =
					m->existing != NULL ? m->existing : m->desc;
			result->n_messages = P->n_messages;
			for (e = P->enums, i = 0; e != NULL; e = e->next_all)
				((const ProtobufCEnumDescriptor **) result->enums)[i++] =
					e->existing != NULL ? e->existing : e->desc;
			result->n_enums = P->n_enums;
			for (sv = P->services, i = 0; sv != NULL; sv = sv->next_all)
				((const ProtobufCSvcDescriptor **) result->services)[i++] =
					sv->existing != NULL ? sv->existing : sv->svc;
			result->n_services = P->n_services;
		}
	}
	if (!ok) {
		result->code = P->code;
		result->line = P->epos.line;
		result->column = P->epos.col;
		result->byte_offset = P->epos.off;
		snprintf(result->message, sizeof result->message, "%s", P->emsg);
	} else {
		result->line = result->column = 0;
	}
	if (!P->adopted) {
		if (ok || (P->built && result->n_messages + result->n_enums +
				       result->n_services > 0))
			result->arena_ = ar;	/* the descriptors stay with the result */
		else
			arena_destroy(ar);
	}
done:
	ok = result->code == PROTOBUF_C_REGISTRY_OK;
	if (result == &local)
		protobuf_c_registry_result_clear(result);
	return ok;
}
