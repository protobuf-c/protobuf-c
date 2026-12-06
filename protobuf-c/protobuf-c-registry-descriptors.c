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
 * Descriptors from descriptor.proto messages (a FileDescriptorSet): see
 * protobuf_c_registry_add_file_descriptor_set(). The input may come from a
 * peer, so nothing about it is assumed beyond that it was unpacked.
 */

#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "google/protobuf/descriptor.pb-c.h"

#include "protobuf-c-registry.h"
#include "protobuf-c-registry-build.h"

#define ERR_SYNTAX PROTOBUF_C_REGISTRY_ERROR_SYNTAX
#define ERR_UNSUPPORTED PROTOBUF_C_REGISTRY_ERROR_UNSUPPORTED
#define ERR_SEMANTIC PROTOBUF_C_REGISTRY_ERROR_SEMANTIC
#define ERR_OPTION PROTOBUF_C_REGISTRY_ERROR_OPTION

/* there are no positions: messages name the file and the thing */
static const Pos no_pos;

static const char *
or_empty(const char *s)
{
	return s != NULL ? s : "";
}

/* A name: an identifier, or (for a package) identifiers joined by dots. */
static const char *
checked_name(Parser *P, const File *file, const char *s, int dotted)
{
	const char *p;
	int start = 1;

	for (p = or_empty(s); *p != '\0'; p++) {
		int alpha = (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
			    *p == '_';

		if (alpha || (!start && *p >= '0' && *p <= '9'))
			start = 0;
		else if (dotted && *p == '.' && !start)
			start = 1;
		else
			break;
	}
	if (*p != '\0' || start)
		fail(P, ERR_SYNTAX, no_pos, "%s: \"%.80s\" is not a name",
		     file->name, or_empty(s));
	return pstrdup(P, s);
}

/* Apply the features that an element sets for itself (editions only). */
static void
merge_features(Parser *P, const File *file, ProtobufCFeatures *f,
	       const Google__Protobuf__FeatureSet *set)
{
	if (file->syntax != 0 || set == NULL)
		return;
#define MERGE(member, max) do { \
		if (set->has_##member && set->member != 0) { \
			if ((int) set->member < 0 || (int) set->member > (max)) \
				fail(P, ERR_UNSUPPORTED, no_pos, \
				     "%s: unknown value of the feature " #member, \
				     file->name); \
			f->member = (uint8_t) set->member; \
		} \
	} while (0)
	MERGE(field_presence, 3);
	MERGE(enum_type, 2);
	MERGE(repeated_field_encoding, 2);
	MERGE(utf8_validation, 3);
	MERGE(message_encoding, 2);
	MERGE(json_format, 2);
#undef MERGE
}

#define FEATURES_OF(options) ((options) != NULL ? (options)->features : NULL)

/* ---- defaults ---- */

/* Undo the C escapes of the default of a bytes field. */
static char *
unescape(Parser *P, const char *s, size_t *len)
{
	char *out = pnew(P, strlen(s) + 1), *o = out;

	while (*s != '\0') {
		int c = (unsigned char) *s++;

		if (c == '\\' && *s != '\0') {
			c = (unsigned char) *s++;
			if (c >= '0' && c <= '7') {
				int i, v = c - '0';

				for (i = 0; i < 2 && *s >= '0' && *s <= '7'; i++)
					v = v * 8 + (*s++ - '0');
				c = v & 0xff;
			} else if (c == 'x') {
				int v = 0, i;

				for (i = 0; i < 2; i++) {
					int d = *s >= '0' && *s <= '9' ? *s - '0'
						: *s >= 'a' && *s <= 'f' ? *s - 'a' + 10
						: *s >= 'A' && *s <= 'F' ? *s - 'A' + 10
						: -1;

					if (d < 0)
						break;
					v = v * 16 + d;
					s++;
				}
				c = v;
			} else {
				c = c == 'n' ? '\n' : c == 'r' ? '\r'
				    : c == 't' ? '\t' : c == 'a' ? '\a'
				    : c == 'b' ? '\b' : c == 'f' ? '\f'
				    : c == 'v' ? '\v' : c;
			}
		}
		*o++ = (char) c;
	}
	*len = (size_t) (o - out);
	return out;
}

/* The text of a default, as the constant that the builder converts. */
static void
set_default(Parser *P, const File *file, Field *f, const char *text)
{
	Const *c = &f->def;
	int is_enum = f->want_type == 1 + PROTOBUF_C_TYPE_ENUM ||
		      (!f->is_scalar && f->want_type == 0);
	ProtobufCType t = f->is_scalar ? f->ptype : PROTOBUF_C_TYPE_MESSAGE;

	f->has_default = 1;
	if (is_enum || t == PROTOBUF_C_TYPE_BOOL) {
		c->kind = C_IDENT;
		c->sval = pstrdup(P, text);
	} else if (t == PROTOBUF_C_TYPE_STRING) {
		c->kind = C_STRING;
		c->sval = pstrdup(P, text);
		c->slen = strlen(text);
	} else if (t == PROTOBUF_C_TYPE_BYTES) {
		c->kind = C_STRING;
		c->sval = unescape(P, text, &c->slen);
	} else {
		if (*text == '-') {
			c->neg = 1;
			text++;
		}
		if (t == PROTOBUF_C_TYPE_FLOAT || t == PROTOBUF_C_TYPE_DOUBLE) {
			if (strcmp(text, "inf") == 0 || strcmp(text, "nan") == 0) {
				c->kind = C_IDENT;
				c->sval = pstrdup(P, text);
			} else {
				c->kind = C_FLOAT;
				c->fval = text_to_double(text, strlen(text));
			}
		} else {
			char *end;

			errno = 0;
			c->kind = C_INT;
			c->ival = strtoull(text, &end, 10);
			if (*text < '0' || *text > '9' || *end != '\0' || errno != 0)
				fail(P, ERR_OPTION, no_pos,
				     "%s: \"%.40s\" is not the default of \"%s\"",
				     file->name, text, f->name);
		}
	}
}

/* ---- fields and messages ---- */

static ProtobufCType
scalar_type(int type)
{
	switch (type) {
	case 1: return PROTOBUF_C_TYPE_DOUBLE;
	case 2: return PROTOBUF_C_TYPE_FLOAT;
	case 3: return PROTOBUF_C_TYPE_INT64;
	case 4: return PROTOBUF_C_TYPE_UINT64;
	case 5: return PROTOBUF_C_TYPE_INT32;
	case 6: return PROTOBUF_C_TYPE_FIXED64;
	case 7: return PROTOBUF_C_TYPE_FIXED32;
	case 8: return PROTOBUF_C_TYPE_BOOL;
	case 9: return PROTOBUF_C_TYPE_STRING;
	case 12: return PROTOBUF_C_TYPE_BYTES;
	case 13: return PROTOBUF_C_TYPE_UINT32;
	case 15: return PROTOBUF_C_TYPE_SFIXED32;
	case 16: return PROTOBUF_C_TYPE_SFIXED64;
	case 17: return PROTOBUF_C_TYPE_SINT32;
	default: return PROTOBUF_C_TYPE_SINT64;	/* 18 */
	}
}

static void
read_field(Parser *P, Message *m, Oneof **oneofs, size_t n_oneofs,
	   const Google__Protobuf__FieldDescriptorProto *d)
{
	const File *file = m->file;
	Field *f = pnew(P, sizeof *f);
	int type = d->has_type ? (int) d->type : 0;
	int label = d->has_label ? (int) d->label : 1;
	Oneof *oneof = NULL;

	f->name = checked_name(P, file, d->name, 0);
	if (!d->has_number || d->number <= 0 ||
	    (uint32_t) d->number > MAX_FIELD_NUMBER ||
	    (d->number >= 19000 && d->number <= 19999))
		fail(P, PROTOBUF_C_REGISTRY_ERROR_FIELD_NUMBER, no_pos,
		     "%s: the number of \"%s\" is not valid", file->name, f->name);
	f->number = (uint32_t) d->number;
	if (d->has_oneof_index && !d->proto3_optional) {
		if (d->oneof_index < 0 || (size_t) d->oneof_index >= n_oneofs)
			fail(P, ERR_SEMANTIC, no_pos,
			     "%s: \"%s\" is in a oneof that is not there",
			     file->name, f->name);
		oneof = oneofs[d->oneof_index];
		oneof->n_fields++;
	}
	f->features = oneof != NULL ? oneof->features : m->features;
	if (d->options != NULL) {
		merge_features(P, file, &f->features, d->options->features);
		if (d->options->has_deprecated)
			f->deprecated = d->options->deprecated;
	}

	if (type == 10 ||
	    f->features.message_encoding == PROTOBUF_C_MESSAGE_ENCODING_DELIMITED) {
		if (type == 10 || type == 11)
			fail(P, ERR_UNSUPPORTED, no_pos,
			     "%s: \"%s\" is a group, which is not supported",
			     file->name, f->name);
		f->features.message_encoding =
			PROTOBUF_C_MESSAGE_ENCODING_LENGTH_PREFIXED;
	}
	if (type < 0 || type > 18)
		fail(P, ERR_UNSUPPORTED, no_pos, "%s: the type of \"%s\" is unknown",
		     file->name, f->name);
	if (type == 11 || type == 14 || type == 0) {
		const char *tn = or_empty(d->type_name);

		checked_name(P, file, tn[0] == '.' ? tn + 1 : tn, 1);
		f->type_name = pstrdup(P, tn);
		if (type != 0)
			f->want_type = 1 + (type == 11 ? PROTOBUF_C_TYPE_MESSAGE
						       : PROTOBUF_C_TYPE_ENUM);
	} else {
		f->is_scalar = 1;
		f->ptype = scalar_type(type);
	}

	/* the label, which carries the presence */
	if (label == 3) {
		f->label = L_REPEATED;
	} else if (file->syntax == 2) {
		f->label = label == 2 ? L_REQUIRED : L_OPTIONAL;
	} else if (file->syntax == 3) {
		if (label == 2)
			fail(P, ERR_SEMANTIC, no_pos,
			     "%s: \"%s\" is required, in proto3", file->name, f->name);
		f->label = d->proto3_optional ? L_OPTIONAL : L_IMPLICIT;
	} else if (f->features.field_presence ==
		   PROTOBUF_C_FIELD_PRESENCE_LEGACY_REQUIRED) {
		f->label = L_REQUIRED;
	} else {
		/* messages and oneof members always have presence */
		f->label = f->features.field_presence ==
			   PROTOBUF_C_FIELD_PRESENCE_IMPLICIT &&
			   oneof == NULL && type != 11 ? L_IMPLICIT : L_OPTIONAL;
	}
	if (file->syntax != 0) {
		/* as the parser has them */
		f->features.field_presence =
			f->label == L_REQUIRED
			? PROTOBUF_C_FIELD_PRESENCE_LEGACY_REQUIRED
			: file->syntax == 3 && f->label != L_OPTIONAL
			  ? PROTOBUF_C_FIELD_PRESENCE_IMPLICIT
			  : PROTOBUF_C_FIELD_PRESENCE_EXPLICIT;
		if (d->options != NULL && d->options->has_packed) {
			f->packed_set = 1;
			f->features.repeated_field_encoding = d->options->packed
				? PROTOBUF_C_REPEATED_FIELD_ENCODING_PACKED
				: PROTOBUF_C_REPEATED_FIELD_ENCODING_EXPANDED;
		}
	}
	if (d->json_name != NULL && d->json_name[0] != '\0')
		f->json_name = pstrdup(P, d->json_name);
	if (d->default_value != NULL)
		set_default(P, file, f, d->default_value);
	f->oneof = oneof;
	add_field(m, f);
}

static void
read_enum(Parser *P, File *file, Message *parent,
	  const ProtobufCFeatures *scope,
	  const Google__Protobuf__EnumDescriptorProto *d)
{
	Enum *e = new_enum(P, parent, checked_name(P, file, d->name, 0), no_pos);
	size_t i;

	e->file = file;
	e->features = *scope;
	if (d->options != NULL) {
		merge_features(P, file, &e->features, d->options->features);
		e->allow_alias = d->options->allow_alias;
	}
	if (d->n_value == 0)
		fail(P, ERR_SEMANTIC, no_pos, "%s: the enum \"%s\" has no values",
		     file->name, e->name);
	for (i = 0; i < d->n_value; i++) {
		EnumValue *v = pnew(P, sizeof *v);

		v->name = checked_name(P, file, d->value[i]->name, 0);
		v->number = d->value[i]->number;
		*e->values_tail = v;
		e->values_tail = &v->next;
		e->n_values++;
	}
}

static void
read_message(Parser *P, File *file, Message *parent,
	     const ProtobufCFeatures *scope,
	     const Google__Protobuf__DescriptorProto *d, int depth)
{
	Message *m;
	Oneof **oneofs;
	size_t i, j;

	if (depth > MAX_NESTING)
		fail(P, ERR_SYNTAX, no_pos, "%s: messages nested too deeply",
		     file->name);
	m = new_message(P, parent, checked_name(P, file, d->name, 0), no_pos);
	m->file = file;
	m->features = *scope;
	if (d->options != NULL) {
		merge_features(P, file, &m->features, d->options->features);
		m->is_map_entry = d->options->map_entry;
	}
	oneofs = pnew(P, (d->n_oneof_decl + 1) * sizeof *oneofs);
	for (i = 0; i < d->n_oneof_decl; i++) {
		Oneof *o;
		int real = 0;

		/* the oneof of a proto3 `optional` is not one */
		for (j = 0; j < d->n_field; j++)
			if (d->field[j]->has_oneof_index &&
			    d->field[j]->oneof_index == (int32_t) i &&
			    !d->field[j]->proto3_optional)
				real = 1;
		if (!real)
			continue;
		o = pnew(P, sizeof *o);
		o->name = checked_name(P, file, d->oneof_decl[i]->name, 0);
		o->features = m->features;
		merge_features(P, file, &o->features,
			       FEATURES_OF(d->oneof_decl[i]->options));
		*m->oneofs_tail = o;
		m->oneofs_tail = &o->next;
		oneofs[i] = o;
	}
	for (i = 0; i < d->n_field; i++) {
		const Google__Protobuf__FieldDescriptorProto *fd = d->field[i];

		if (fd->has_oneof_index && !fd->proto3_optional &&
		    (fd->oneof_index < 0 ||
		     (size_t) fd->oneof_index >= d->n_oneof_decl))
			fail(P, ERR_SEMANTIC, no_pos,
			     "%s: a field of \"%s\" is in a oneof that is not there",
			     file->name, m->name);
		read_field(P, m, oneofs, d->n_oneof_decl, fd);
	}
	for (i = 0; i < d->n_enum_type; i++)
		read_enum(P, file, m, &m->features, d->enum_type[i]);
	for (i = 0; i < d->n_nested_type; i++)
		read_message(P, file, m, &m->features, d->nested_type[i],
			     depth + 1);
}

static void
read_service(Parser *P, File *file,
	     const Google__Protobuf__ServiceDescriptorProto *d)
{
	Service *sv = new_service(P, file, checked_name(P, file, d->name, 0),
				  no_pos);
	size_t i;

	for (i = 0; i < d->n_method; i++) {
		const Google__Protobuf__MethodDescriptorProto *md = d->method[i];
		Method *m = pnew(P, sizeof *m);
		const char *in = or_empty(md->input_type);
		const char *out = or_empty(md->output_type);

		m->name = checked_name(P, file, md->name, 0);
		checked_name(P, file, in[0] == '.' ? in + 1 : in, 1);
		checked_name(P, file, out[0] == '.' ? out + 1 : out, 1);
		m->input_name = pstrdup(P, in);
		m->output_name = pstrdup(P, out);
		m->client_streaming = md->client_streaming;
		m->server_streaming = md->server_streaming;
		add_method(sv, m);
	}
}

/* ---- files ---- */

static void
read_file(Parser *P, const Google__Protobuf__FileDescriptorProto *d)
{
	File *file = pnew(P, sizeof *file);
	const char *syntax = or_empty(d->syntax);
	size_t i;

	file->name = pstrdup(P, or_empty(d->name));
	file->package = "";
	if (syntax[0] == '\0' || strcmp(syntax, "proto2") == 0)
		file->syntax = 2;
	else if (strcmp(syntax, "proto3") == 0)
		file->syntax = 3;
	else if (strcmp(syntax, "editions") == 0)
		file->syntax = 0;
	else
		fail(P, ERR_UNSUPPORTED, no_pos, "%s: unknown syntax \"%.20s\"",
		     file->name, syntax);
	if (file->syntax == 0) {
		/* edition 2023: what proto3 does, but explicit presence */
		if (!d->has_edition ||
		    d->edition != GOOGLE__PROTOBUF__EDITION__EDITION_2023)
			fail(P, ERR_UNSUPPORTED, no_pos,
			     "%s: this edition is not supported", file->name);
		pc_reg__syntax_features(&file->features, 3);
		file->features.field_presence =
			PROTOBUF_C_FIELD_PRESENCE_EXPLICIT;
		merge_features(P, file, &file->features,
			       FEATURES_OF(d->options));
	} else {
		pc_reg__syntax_features(&file->features, file->syntax);
	}
	if (d->package != NULL && d->package[0] != '\0')
		file->package = checked_name(P, file, d->package, 1);
	for (i = 0; i < d->n_message_type; i++)
		read_message(P, file, NULL, &file->features, d->message_type[i],
			     0);
	for (i = 0; i < d->n_enum_type; i++)
		read_enum(P, file, NULL, &file->features, d->enum_type[i]);
	for (i = 0; i < d->n_service; i++)
		read_service(P, file, d->service[i]);
}

static void
descriptor_set_front(Parser *P, void *arg)
{
	const Google__Protobuf__FileDescriptorSet *set = arg;
	size_t i, j;

	for (i = 0; i < set->n_file; i++) {
		/* a file may be listed again */
		for (j = 0; j < i; j++)
			if (strcmp(or_empty(set->file[j]->name),
				   or_empty(set->file[i]->name)) == 0)
				break;
		if (j == i)
			read_file(P, set->file[i]);
	}
}

protobuf_c_boolean
protobuf_c_registry_add_file_descriptor_set(
	ProtobufCRegistry *registry,
	const struct Google__Protobuf__FileDescriptorSet *set,
	ProtobufCRegistryResult *result)
{
	return pc_reg__build(registry, result, descriptor_set_front,
			     (void *) set, 1);
}

protobuf_c_boolean
protobuf_c_registry_add_file_descriptor_set_data(
	ProtobufCRegistry *registry, size_t len, const uint8_t *data,
	ProtobufCRegistryResult *result)
{
	Google__Protobuf__FileDescriptorSet *set =
		google__protobuf__file_descriptor_set__unpack(NULL, len, data);
	protobuf_c_boolean ok;

	if (set == NULL) {
		if (result != NULL) {
			memset(result, 0, sizeof *result);
			result->code = PROTOBUF_C_REGISTRY_ERROR_SYNTAX;
			strcpy(result->message, "not a FileDescriptorSet");
		}
		return 0;
	}
	ok = protobuf_c_registry_add_file_descriptor_set(
		registry, (const void *) set, result);
	google__protobuf__file_descriptor_set__free_unpacked(set, NULL);
	return ok;
}
