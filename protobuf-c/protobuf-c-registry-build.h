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
 * Between the two front ends that make descriptors (the .proto parser, and
 * the reader of FileDescriptorSets) and the builder they share (not
 * installed). A front end fills in a tree of files, messages, enums and
 * services; the builder resolves the names of types, checks, lays out and
 * builds the descriptors and adds them to the registry.
 */

#ifndef PROTOBUF_C_REGISTRY_BUILD_H
#define PROTOBUF_C_REGISTRY_BUILD_H

#include <setjmp.h>
#include <stddef.h>
#include <stdint.h>

#include "protobuf-c-registry.h"

#define MAX_NESTING 64
#define MAX_FIELD_NUMBER 536870911u
#define ARENA_CHUNK ((size_t) 16 << 10)
#define ALIGN_OF(type) offsetof(struct { char c; type t; }, t)

typedef ProtobufCRegistryErrorCode ErrorCode;

typedef struct Chunk Chunk;
struct Chunk {
	Chunk *next;
	size_t cap, used;
};

typedef struct {
	ProtobufCAllocator *a;
	Chunk *chunks;
} Arena;

typedef struct {
	size_t off, line, col;
} Pos;

typedef enum { T_EOF, T_IDENT, T_INT, T_FLOAT, T_STRING, T_SYM } TokKind;

typedef struct {
	TokKind kind;
	Pos pos;
	size_t len;		/* of the text of the token */
	const char *text;	/* in the input; for T_IDENT, T_SYM */
	char sym;
	uint64_t ival;
	double fval;
	char *sval;		/* T_STRING: decoded, NUL terminated */
	size_t slen;
} Tok;

/* ------------------------------------------------------------------ */
/* the syntax tree */

typedef enum { L_IMPLICIT, L_OPTIONAL, L_REQUIRED, L_REPEATED } Label;

typedef enum { C_NONE, C_INT, C_FLOAT, C_STRING, C_IDENT, C_AGGREGATE } ConstKind;

typedef struct {
	ConstKind kind;
	Pos pos;
	int neg;
	uint64_t ival;		/* magnitude */
	double fval;
	char *sval;		/* a string, or an identifier */
	size_t slen;
} Const;

typedef struct Message Message;
typedef struct Enum Enum;
typedef struct Field Field;
typedef struct Oneof Oneof;
typedef struct Service Service;

/* A .proto file, from the text or from a FileDescriptorProto. */
typedef struct File {
	const char *name;		/* NULL for the text of the parser */
	int syntax;			/* 2 or 3; 0 for editions */
	const char *package;		/* "" if none */
	ProtobufCFeatures features;	/* resolved */
} File;

typedef struct Method Method;
struct Method {
	Method *next;
	Pos pos;
	const char *name;
	const char *input_name, *output_name;	/* as written */
	int client_streaming, server_streaming;
	Message *rinput, *routput;		/* being built, or ... */
	const ProtobufCMessageDescriptor *xinput, *xoutput;	/* ... known */
};

struct Service {
	Service *next_all;
	File *file;
	Pos pos;
	const char *name;
	char *full_name;
	Method *methods, **methods_tail;
	size_t n_methods;
	ProtobufCServiceDescriptor *desc;
	ProtobufCSvcDescriptor *svc;
	const ProtobufCSvcDescriptor *existing;	/* an identical one */
};

typedef struct Range {
	struct Range *next;
	Pos pos;
	int64_t lo, hi;
} Range;

typedef struct Name {
	struct Name *next;
	Pos pos;
	const char *name;
} Name;

struct Oneof {
	Oneof *next;
	Pos pos;
	const char *name;
	size_t n_fields;
	int placed;
	size_t case_off, union_off;
	ProtobufCFeatures features;	/* descriptor sets only */
};

struct Field {
	Field *next;
	Message *owner;
	Pos pos_name, pos_type, pos_number;
	const char *name;
	uint32_t number;
	Label label;
	int is_scalar;			/* ptype is set: a scalar type was named */
	ProtobufCType ptype;
	const char *type_name;		/* if not scalar: as written */
	Oneof *oneof;
	int is_map;
	Message *map_entry;
	int packed_set, packed, deprecated;
	const char *json_name;
	int has_default;
	Const def;
	int want_type;			/* of type_name: 1 + ProtobufCType, or 0 */
	ProtobufCFeatures features;	/* resolved */
	/* resolved */
	Message *rmsg;
	Enum *renum;
	const ProtobufCMessageDescriptor *xmsg;
	const ProtobufCEnumDescriptor *xenum;
	void *defptr;			/* the converted default */
	/* layout */
	size_t qoff, off;
};

struct Message {
	Message *next_all;
	File *file;
	ProtobufCFeatures features;
	const ProtobufCMessageDescriptor *existing;	/* an identical one */
	Message *parent;
	Pos pos;
	const char *name;
	char *full_name;
	Field *fields, **fields_tail;
	size_t n_fields;
	Oneof *oneofs, **oneofs_tail;
	Range *reserved_ranges, **ranges_tail;
	Name *reserved_names, **names_tail;
	int is_map_entry;
	ProtobufCMessageDescriptor *desc;
};

typedef struct EnumValue {
	struct EnumValue *next;
	Pos pos;
	const char *name;
	int32_t number;
} EnumValue;

struct Enum {
	Enum *next_all;
	File *file;
	ProtobufCFeatures features;
	const ProtobufCEnumDescriptor *existing;	/* an identical one */
	Message *parent;
	Pos pos;
	const char *name;
	char *full_name;
	EnumValue *values, **values_tail;
	size_t n_values;
	int allow_alias;
	Range *reserved_ranges, **ranges_tail;
	Name *reserved_names, **names_tail;
	ProtobufCEnumDescriptor *desc;
};

/* ------------------------------------------------------------------ */
/* symbols */

typedef struct {
	const char *name;
	Message *msg;
	Enum *en;
	int ns;			/* a prefix of a name: a package or an enclosing message */
	int val;		/* an enum value */
	Service *svc;
} Sym;

typedef struct {
	Sym *slots;
	size_t cap, n;
} SymTable;

/* ------------------------------------------------------------------ */
/* the parser */

typedef struct {
	Arena *arena;
	ProtobufCRegistry *registry;
	jmp_buf jb;
	const char *in;
	size_t len, at, line, col;

	Tok la[3];
	size_t n_la;

	int syntax;			/* the parser: 2 or 3 */
	const char *package;		/* the parser: "" if none */
	File *file;			/* the parser's */
	Service *services, **services_tail;
	size_t n_services;
	/* keep what the registry has if what we make is identical to it */
	int allow_identical;
	int have_package;
	Message *messages, **messages_tail;	/* all, in order of declaration */
	Enum *enums, **enums_tail;
	size_t n_messages, n_enums;
	SymTable syms;

	const ProtobufCFeatures *feats[16];
	size_t n_feats;
	int built, adopted;

	/* the error */
	ErrorCode code;
	Pos epos;
	char emsg[256];
} Parser;

/* shared helpers */
#if defined(__GNUC__)
__attribute__((noreturn, format(printf, 4, 5)))
#endif
void pc_reg__fail(Parser *P, ErrorCode code, Pos pos, const char *fmt, ...);
void *pc_reg__pnew(Parser *P, size_t n);
char *pc_reg__pstrndup(Parser *P, const char *s, size_t n);
char *pc_reg__pstrdup(Parser *P, const char *s);
char *pc_reg__pjoin(Parser *P, const char *a, const char *b);
char *pc_reg__camel(Parser *P, const char *name);
Message *pc_reg__new_message(Parser *P, Message *parent, const char *name,
			     Pos pos);
Enum *pc_reg__new_enum(Parser *P, Message *parent, const char *name, Pos pos);
Service *pc_reg__new_service(Parser *P, File *file, const char *name, Pos pos);
void pc_reg__add_field(Message *m, Field *f);
void pc_reg__add_method(Service *s, Method *m);
double pc_reg__text_to_double(const char *t, size_t n);
void pc_reg__syntax_features(ProtobufCFeatures *out, int syntax);

/* Run `front`, which fills in the tree, and build what it made. */
protobuf_c_boolean pc_reg__build(ProtobufCRegistry *registry,
				 ProtobufCRegistryResult *result,
				 void (*front)(Parser *P, void *arg), void *arg,
				 int allow_identical);

#define fail pc_reg__fail
#define pnew pc_reg__pnew
#define pstrndup pc_reg__pstrndup
#define pstrdup pc_reg__pstrdup
#define pjoin pc_reg__pjoin
#define camel pc_reg__camel
#define new_message pc_reg__new_message
#define new_enum pc_reg__new_enum
#define new_service pc_reg__new_service
#define add_field pc_reg__add_field
#define add_method pc_reg__add_method
#define text_to_double pc_reg__text_to_double

#endif /* PROTOBUF_C_REGISTRY_BUILD_H */
