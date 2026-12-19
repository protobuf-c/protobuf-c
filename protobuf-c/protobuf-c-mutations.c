/*
 * Copyright (c) 2008-2025, Dave Benson and the protobuf-c authors.
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * The mutation API: protobuf_c_message_copy() and protobuf_c_message_merge(), and what the functions that
 * the generator option `setters` makes call (protobuf-c-mutations.h). See SETTERS.md.
 */

#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include "protobuf-c-mutations.h"

#define TRUE 1
#define FALSE 0

#define STRUCT_MEMBER_P(struct_p, struct_offset) \
	((void *) ((uint8_t *) (struct_p) + (struct_offset)))
#define STRUCT_MEMBER(member_type, struct_p, struct_offset) \
	(*(member_type *) STRUCT_MEMBER_P((struct_p), (struct_offset)))
#define STRUCT_MEMBER_PTR(member_type, struct_p, struct_offset) \
	((member_type *) STRUCT_MEMBER_P((struct_p), (struct_offset)))

#define ASSERT_IS_MESSAGE(message) \
	assert((message)->descriptor->magic == PROTOBUF_C__MESSAGE_DESCRIPTOR_MAGIC)

static void *
system_alloc(void *allocator_data, size_t size)
{
	(void) allocator_data;
	return malloc(size);
}

static void
system_free(void *allocator_data, void *data)
{
	(void) allocator_data;
	free(data);
}

/* what a NULL allocator means */
static ProtobufCAllocator system_allocator = { &system_alloc, &system_free, NULL };

static inline void *
do_alloc(ProtobufCAllocator *allocator, size_t size)
{
	return allocator->alloc(allocator->allocator_data, size);
}

static inline void
do_free(ProtobufCAllocator *allocator, void *data)
{
	if (data != NULL)
		allocator->free(allocator->allocator_data, data);
}

/* the size of a field's value, in the struct or in the array of a repeated field */
static size_t
sizeof_elt_in_repeated_array(ProtobufCType type)
{
	switch (type) {
	case PROTOBUF_C_TYPE_SINT64:
	case PROTOBUF_C_TYPE_INT64:
	case PROTOBUF_C_TYPE_UINT64:
	case PROTOBUF_C_TYPE_SFIXED64:
	case PROTOBUF_C_TYPE_FIXED64:
	case PROTOBUF_C_TYPE_DOUBLE:
		return 8;
	case PROTOBUF_C_TYPE_BOOL:
		return sizeof(protobuf_c_boolean);
	case PROTOBUF_C_TYPE_STRING:
	case PROTOBUF_C_TYPE_MESSAGE:
		return sizeof(void *);
	case PROTOBUF_C_TYPE_BYTES:
		return sizeof(ProtobufCBinaryData);
	default:
		return 4;
	}
}

/* Is a field without presence at the value that is not written? */
static protobuf_c_boolean
field_is_zeroish(const ProtobufCFieldDescriptor *field, const void *member)
{
	switch (field->type) {
	case PROTOBUF_C_TYPE_STRING: {
		const char *str = *(const char * const *) member;

		return str == NULL || *str == '\0';
	}
	case PROTOBUF_C_TYPE_FLOAT:
		return 0 == *(const float *) member;
	case PROTOBUF_C_TYPE_DOUBLE:
		return 0 == *(const double *) member;
	case PROTOBUF_C_TYPE_BOOL:
		return 0 == *(const protobuf_c_boolean *) member;
	default:
		if (sizeof_elt_in_repeated_array(field->type) == 8)
			return 0 == *(const uint64_t *) member;
		return 0 == *(const uint32_t *) member;
	}
}

/*
 * Copying and merging. A copy is allocated piece by piece, as unpacking does, so that
 * protobuf_c_message_free_unpacked() releases it: copy_value() and free_value() follow that function's rules
 * for what is owned (everything but a field's default, `def`, which is static).
 */

static void *
duplicate(ProtobufCAllocator *allocator, const void *data, size_t len)
{
	void *rv = do_alloc(allocator, len != 0 ? len : 1);

	if (rv != NULL && len != 0)
		memcpy(rv, data, len);
	return rv;
}

/* Copy the value of type `field->type` at `from` to `to`, which holds nothing. */
static protobuf_c_boolean
copy_value(ProtobufCAllocator *allocator, const ProtobufCFieldDescriptor *field,
	   const void *def, void *to, const void *from)
{
	if (field->type == PROTOBUF_C_TYPE_STRING) {
		const char *str = *(const char * const *) from;

		if (str == NULL || str == def) {
			*(const char **) to = str;
		} else {
			*(char **) to = duplicate(allocator, str, strlen(str) + 1);
			return *(char **) to != NULL;
		}
	} else if (field->type == PROTOBUF_C_TYPE_BYTES) {
		const ProtobufCBinaryData *bd = from;
		const ProtobufCBinaryData *def_bd = def;
		ProtobufCBinaryData *out = to;

		if (def_bd != NULL && bd->data == def_bd->data) {
			*out = *bd;
		} else {
			out->len = bd->len;
			out->data = NULL;
			if (bd->len != 0) {
				out->data = duplicate(allocator, bd->data, bd->len);
				return out->data != NULL;
			}
		}
	} else if (field->type == PROTOBUF_C_TYPE_MESSAGE) {
		const ProtobufCMessage *sub = *(const ProtobufCMessage * const *) from;

		if (sub == NULL || sub == def) {
			*(const ProtobufCMessage **) to = sub;
		} else {
			*(ProtobufCMessage **) to = protobuf_c_message_copy(sub, allocator);
			return *(ProtobufCMessage **) to != NULL;
		}
	} else {
		memcpy(to, from, sizeof_elt_in_repeated_array(field->type));
	}
	return TRUE;
}

static void
free_value(ProtobufCAllocator *allocator, const ProtobufCFieldDescriptor *field,
	   const void *def, void *value)
{
	if (field->type == PROTOBUF_C_TYPE_STRING) {
		char *str = *(char **) value;

		if (str != NULL && str != def)
			do_free(allocator, str);
	} else if (field->type == PROTOBUF_C_TYPE_BYTES) {
		uint8_t *data = ((ProtobufCBinaryData *) value)->data;
		const ProtobufCBinaryData *def_bd = def;

		if (data != NULL && (def_bd == NULL || def_bd->data != data))
			do_free(allocator, data);
	} else if (field->type == PROTOBUF_C_TYPE_MESSAGE) {
		ProtobufCMessage *sub = *(ProtobufCMessage **) value;

		if (sub != NULL && sub != def)
			protobuf_c_message_free_unpacked(sub, allocator);
	}
}

/* Free all that a message owns. Its struct stays, with pointers that dangle. */
static void
free_contents(ProtobufCAllocator *allocator, ProtobufCMessage *message)
{
	const ProtobufCMessageDescriptor *desc = message->descriptor;
	unsigned f;
	size_t i;

	for (f = 0; f < desc->n_fields; f++) {
		const ProtobufCFieldDescriptor *field = desc->fields + f;
		void *member = STRUCT_MEMBER_P(message, field->offset);

		if ((field->flags & PROTOBUF_C_FIELD_FLAG_ONEOF) &&
		    field->id != STRUCT_MEMBER(uint32_t, message, field->quantifier_offset))
			continue;	/* not the selected member of its oneof */
		if (field->label == PROTOBUF_C_LABEL_REPEATED) {
			size_t n = STRUCT_MEMBER(size_t, message, field->quantifier_offset);
			uint8_t *array = *(uint8_t **) member;
			size_t size = sizeof_elt_in_repeated_array(field->type);

			for (i = 0; array != NULL && i < n; i++)
				free_value(allocator, field, NULL, array + i * size);
			do_free(allocator, array);
		} else {
			free_value(allocator, field, field->default_value, member);
		}
	}
	for (i = 0; i < message->n_unknown_fields; i++)
		do_free(allocator, message->unknown_fields[i].data);
	do_free(allocator, message->unknown_fields);
}

/* The state that __init() gives, from the descriptor if the file has no __init(). */
static void
init_message(const ProtobufCMessageDescriptor *desc, ProtobufCMessage *message)
{
	unsigned f;

	if (desc->message_init != NULL) {
		protobuf_c_message_init(desc, message);
		return;
	}
	memset(message, 0, desc->sizeof_message);
	message->descriptor = desc;
	for (f = 0; f < desc->n_fields; f++) {
		const ProtobufCFieldDescriptor *field = desc->fields + f;

		if (field->default_value == NULL || field->label == PROTOBUF_C_LABEL_REPEATED ||
		    (field->flags & PROTOBUF_C_FIELD_FLAG_ONEOF))
			continue;
		if (field->type == PROTOBUF_C_TYPE_STRING || field->type == PROTOBUF_C_TYPE_MESSAGE)
			*(const void **) STRUCT_MEMBER_P(message, field->offset) = field->default_value;
		else
			memcpy(STRUCT_MEMBER_P(message, field->offset), field->default_value,
			       sizeof_elt_in_repeated_array(field->type));
	}
}

void
protobuf_c_message_clear_unpacked(ProtobufCMessage *message,
				  ProtobufCAllocator *allocator)
{
	if (message == NULL)
		return;
	ASSERT_IS_MESSAGE(message);
	free_contents(allocator != NULL ? allocator : &system_allocator, message);
	init_message(message->descriptor, message);
}

/* Make `copy`, a struct that holds nothing, a copy of `message`. */
static protobuf_c_boolean
copy_into(ProtobufCAllocator *allocator, ProtobufCMessage *copy,
	  const ProtobufCMessage *message)
{
	const ProtobufCMessageDescriptor *desc = message->descriptor;
	unsigned f;
	size_t i;

	memcpy(copy, message, desc->sizeof_message);

	/* first leave the copy with nothing of the original's, so that it can be freed at any point */
	copy->n_unknown_fields = 0;
	copy->unknown_fields = NULL;
	for (f = 0; f < desc->n_fields; f++) {
		const ProtobufCFieldDescriptor *field = desc->fields + f;
		void *member = STRUCT_MEMBER_P(copy, field->offset);

		if ((field->flags & PROTOBUF_C_FIELD_FLAG_ONEOF) &&
		    field->id != STRUCT_MEMBER(uint32_t, copy, field->quantifier_offset))
			continue;	/* not the selected member of its oneof */
		if (field->label == PROTOBUF_C_LABEL_REPEATED) {
			STRUCT_MEMBER(size_t, copy, field->quantifier_offset) = 0;
			*(void **) member = NULL;
		} else if (field->type == PROTOBUF_C_TYPE_STRING ||
			   field->type == PROTOBUF_C_TYPE_MESSAGE) {
			*(const void **) member = field->default_value;
		} else if (field->type == PROTOBUF_C_TYPE_BYTES) {
			memset(member, 0, sizeof(ProtobufCBinaryData));
		}
	}

	for (f = 0; f < desc->n_fields; f++) {
		const ProtobufCFieldDescriptor *field = desc->fields + f;
		const void *from = STRUCT_MEMBER_P(message, field->offset);
		void *to = STRUCT_MEMBER_P(copy, field->offset);

		if ((field->flags & PROTOBUF_C_FIELD_FLAG_ONEOF) &&
		    field->id != STRUCT_MEMBER(uint32_t, copy, field->quantifier_offset))
			continue;
		if (field->label == PROTOBUF_C_LABEL_REPEATED) {
			size_t n = STRUCT_MEMBER(size_t, message, field->quantifier_offset);
			const uint8_t *array = *(uint8_t * const *) from;
			size_t size = sizeof_elt_in_repeated_array(field->type);
			uint8_t *new_array;

			if (n == 0 || array == NULL)
				continue;
			new_array = do_alloc(allocator, n * size);
			if (new_array == NULL)
				goto fail;
			memset(new_array, 0, n * size);
			*(void **) to = new_array;
			STRUCT_MEMBER(size_t, copy, field->quantifier_offset) = n;
			for (i = 0; i < n; i++)
				if (!copy_value(allocator, field, NULL,
						new_array + i * size, array + i * size))
					goto fail;
		} else if (!copy_value(allocator, field, field->default_value, to, from)) {
			if (field->type == PROTOBUF_C_TYPE_BYTES)
				((ProtobufCBinaryData *) to)->len = 0;
			goto fail;
		}
	}

	if (message->n_unknown_fields > 0) {
		copy->unknown_fields = do_alloc(allocator, message->n_unknown_fields *
						sizeof(ProtobufCMessageUnknownField));
		if (copy->unknown_fields == NULL)
			goto fail;
		for (i = 0; i < message->n_unknown_fields; i++) {
			copy->unknown_fields[i] = message->unknown_fields[i];
			copy->unknown_fields[i].data =
				duplicate(allocator, message->unknown_fields[i].data,
					  message->unknown_fields[i].len);
			if (copy->unknown_fields[i].data == NULL)
				goto fail;
			copy->n_unknown_fields = i + 1;
		}
	}
	return TRUE;

fail:
	free_contents(allocator, copy);
	init_message(desc, copy);
	return FALSE;
}

ProtobufCMessage *
protobuf_c_message_copy(const ProtobufCMessage *message,
			ProtobufCAllocator *allocator)
{
	ProtobufCMessage *copy;

	if (message == NULL)
		return NULL;
	ASSERT_IS_MESSAGE(message);
	if (allocator == NULL)
		allocator = &system_allocator;
	copy = do_alloc(allocator, message->descriptor->sizeof_message);
	if (copy != NULL && !copy_into(allocator, copy, message)) {
		do_free(allocator, copy);
		return NULL;
	}
	return copy;
}

protobuf_c_boolean
protobuf_c_message_copy_onto(ProtobufCMessage *dst,
			     const ProtobufCMessage *src,
			     ProtobufCAllocator *allocator)
{
	ASSERT_IS_MESSAGE(src);
	return copy_into(allocator != NULL ? allocator : &system_allocator, dst, src);
}

/* Is the singular field, not in a oneof, set in `message`, so that a merge takes it? */
static protobuf_c_boolean
field_is_set(const ProtobufCFieldDescriptor *field, const ProtobufCMessage *message)
{
	const void *member = STRUCT_MEMBER_P(message, field->offset);

	if (field->type == PROTOBUF_C_TYPE_MESSAGE) {
		const void *sub = *(const void * const *) member;

		return sub != NULL && sub != field->default_value;
	}
	if (field->label == PROTOBUF_C_LABEL_NONE) {
		if (field->type == PROTOBUF_C_TYPE_BYTES)
			return ((const ProtobufCBinaryData *) member)->len != 0;
		return !field_is_zeroish(field, member);
	}
	if (field->type == PROTOBUF_C_TYPE_STRING) {
		const char *str = *(const char * const *) member;

		return str != NULL && (field->label == PROTOBUF_C_LABEL_REQUIRED ||
				       str != field->default_value);
	}
	if (field->label == PROTOBUF_C_LABEL_OPTIONAL)
		return STRUCT_MEMBER(protobuf_c_boolean, message, field->quantifier_offset);
	return TRUE;	/* required */
}

/* Append `src`'s elements of a repeated field to `dst`'s. */
static protobuf_c_boolean
merge_repeated(ProtobufCAllocator *allocator, const ProtobufCFieldDescriptor *field,
	       ProtobufCMessage *dst, const ProtobufCMessage *src)
{
	size_t n_dst = STRUCT_MEMBER(size_t, dst, field->quantifier_offset);
	size_t n_src = STRUCT_MEMBER(size_t, src, field->quantifier_offset);
	uint8_t **array = STRUCT_MEMBER_PTR(uint8_t *, dst, field->offset);
	const uint8_t *from = STRUCT_MEMBER(const uint8_t *, src, field->offset);
	size_t size = sizeof_elt_in_repeated_array(field->type);
	uint8_t *new_array;
	size_t i;

	if (n_src == 0)
		return TRUE;
	new_array = do_alloc(allocator, (n_dst + n_src) * size);
	if (new_array == NULL)
		return FALSE;
	memset(new_array + n_dst * size, 0, n_src * size);
	for (i = 0; i < n_src; i++) {
		if (!copy_value(allocator, field, NULL,
				new_array + (n_dst + i) * size, from + i * size)) {
			while (i-- > 0)
				free_value(allocator, field, NULL, new_array + (n_dst + i) * size);
			do_free(allocator, new_array);
			return FALSE;
		}
	}
	if (n_dst != 0)
		memcpy(new_array, *array, n_dst * size);
	if (*array != NULL)
		do_free(allocator, *array);
	*array = new_array;
	STRUCT_MEMBER(size_t, dst, field->quantifier_offset) = n_dst + n_src;
	return TRUE;
}

static protobuf_c_boolean
merge_unknown_fields(ProtobufCAllocator *allocator,
		     ProtobufCMessage *dst, const ProtobufCMessage *src)
{
	unsigned n_dst = dst->n_unknown_fields, n_src = src->n_unknown_fields, i;
	ProtobufCMessageUnknownField *fields;

	if (n_src == 0)
		return TRUE;
	fields = do_alloc(allocator, (size_t) (n_dst + n_src) * sizeof *fields);
	if (fields == NULL)
		return FALSE;
	for (i = 0; i < n_src; i++) {
		fields[n_dst + i] = src->unknown_fields[i];
		fields[n_dst + i].data = duplicate(allocator, src->unknown_fields[i].data,
						   src->unknown_fields[i].len);
		if (fields[n_dst + i].data == NULL) {
			while (i-- > 0)
				do_free(allocator, fields[n_dst + i].data);
			do_free(allocator, fields);
			return FALSE;
		}
	}
	if (n_dst != 0)
		memcpy(fields, dst->unknown_fields, n_dst * sizeof *fields);
	if (dst->unknown_fields != NULL)
		do_free(allocator, dst->unknown_fields);
	dst->unknown_fields = fields;
	dst->n_unknown_fields = n_dst + n_src;
	return TRUE;
}

protobuf_c_boolean
protobuf_c_message_merge(ProtobufCMessage *dst, const ProtobufCMessage *src,
			 ProtobufCAllocator *allocator)
{
	const ProtobufCMessageDescriptor *desc;
	unsigned f, g;

	ASSERT_IS_MESSAGE(dst);
	ASSERT_IS_MESSAGE(src);
	desc = dst->descriptor;
	if (src->descriptor != desc || src == dst)
		return FALSE;
	if (allocator == NULL)
		allocator = &system_allocator;

	for (f = 0; f < desc->n_fields; f++) {
		const ProtobufCFieldDescriptor *field = desc->fields + f;
		void *to = STRUCT_MEMBER_P(dst, field->offset);
		const void *from = STRUCT_MEMBER_P(src, field->offset);
		uint32_t *dst_case = NULL;
		union {
			uint64_t scalar;
			void *pointer;
			ProtobufCBinaryData bytes;
		} value;

		if (field->label == PROTOBUF_C_LABEL_REPEATED) {
			if (!merge_repeated(allocator, field, dst, src))
				return FALSE;
			continue;
		}
		if (field->flags & PROTOBUF_C_FIELD_FLAG_ONEOF) {
			if (STRUCT_MEMBER(uint32_t, src, field->quantifier_offset) != field->id)
				continue;
			dst_case = STRUCT_MEMBER_PTR(uint32_t, dst, field->quantifier_offset);
		} else if (!field_is_set(field, src)) {
			continue;
		}

		/* a sub-message that both have is merged where it is */
		if (field->type == PROTOBUF_C_TYPE_MESSAGE &&
		    (dst_case == NULL || *dst_case == field->id)) {
			ProtobufCMessage *sub = *(ProtobufCMessage **) to;
			const ProtobufCMessage *src_sub = *(const ProtobufCMessage * const *) from;

			if (sub != NULL && sub != field->default_value && src_sub != NULL) {
				if (!protobuf_c_message_merge(sub, src_sub, allocator))
					return FALSE;
				continue;
			}
		}

		/* otherwise the value replaces what is there; it is made first */
		memset(&value, 0, sizeof value);
		if (!copy_value(allocator, field, field->default_value, &value, from))
			return FALSE;
		if (dst_case == NULL) {
			free_value(allocator, field, field->default_value, to);
			if (field->label == PROTOBUF_C_LABEL_OPTIONAL &&
			    field->type != PROTOBUF_C_TYPE_STRING &&
			    field->type != PROTOBUF_C_TYPE_MESSAGE)
				STRUCT_MEMBER(protobuf_c_boolean, dst, field->quantifier_offset) = TRUE;
		} else {
			/* free whichever member of the oneof is selected */
			for (g = 0; g < desc->n_fields; g++) {
				const ProtobufCFieldDescriptor *other = desc->fields + g;

				if ((other->flags & PROTOBUF_C_FIELD_FLAG_ONEOF) &&
				    other->quantifier_offset == field->quantifier_offset &&
				    other->id == *dst_case)
					free_value(allocator, other, other->default_value,
						   STRUCT_MEMBER_P(dst, other->offset));
			}
			*dst_case = field->id;
		}
		memcpy(to, &value, sizeof_elt_in_repeated_array(field->type));
	}
	return merge_unknown_fields(allocator, dst, src);
}

/* ---- what the generated setters call ---- */

void *
protobuf_c_setters_new(ProtobufCAllocator *allocator, const ProtobufCMessageDescriptor *descriptor)
{
	ProtobufCMessage *message = protobuf_c_setters_alloc(allocator, descriptor->sizeof_message);

	if (message != NULL)
		init_message(descriptor, message);
	return message;
}

protobuf_c_boolean
protobuf_c_setters_append_new_n(ProtobufCAllocator *allocator, void *array_member, size_t *n_member,
				size_t n, const ProtobufCMessageDescriptor *descriptor)
{
	void **array;
	size_t old_n = *n_member, i;

	if (n == 0)
		return TRUE;
	memcpy(&array, array_member, sizeof array);	/* a Sub ** */
	array = protobuf_c_setters_grow(allocator, array, old_n, n, sizeof *array);
	if (array == NULL)
		return FALSE;
	memcpy(array_member, &array, sizeof array);
	for (i = 0; i < n; i++) {
		array[old_n + i] = protobuf_c_setters_new(allocator, descriptor);
		if (array[old_n + i] == NULL) {
			while (i-- > 0)
				protobuf_c_setters_free(allocator, array[old_n + i]);
			return FALSE;
		}
	}
	*n_member = old_n + n;
	return TRUE;
}

void *
protobuf_c_setters_alloc(ProtobufCAllocator *allocator, size_t size)
{
	if (size == 0)
		size = 1;
	return do_alloc(allocator != NULL ? allocator : &system_allocator, size);
}

void
protobuf_c_setters_free(ProtobufCAllocator *allocator, const void *data)
{
	do_free(allocator != NULL ? allocator : &system_allocator, (void *) data);
}

void *
protobuf_c_setters_dup(ProtobufCAllocator *allocator, const void *data, size_t len)
{
	void *rv = protobuf_c_setters_alloc(allocator, len);

	if (rv != NULL && len != 0)
		memcpy(rv, data, len);
	return rv;
}

char *
protobuf_c_setters_strdup(ProtobufCAllocator *allocator, const char *str)
{
	return protobuf_c_setters_dup(allocator, str, strlen(str) + 1);
}

void
protobuf_c_setters_free_string(ProtobufCAllocator *allocator, const char *str, const void *def)
{
	if (str != def && str != protobuf_c_empty_string)
		protobuf_c_setters_free(allocator, str);
}

void
protobuf_c_setters_free_bytes(ProtobufCAllocator *allocator, const ProtobufCBinaryData *bytes, const void *def)
{
	if (def == NULL || bytes->data != ((const ProtobufCBinaryData *) def)->data)
		protobuf_c_setters_free(allocator, bytes->data);
}

void
protobuf_c_setters_free_message(ProtobufCAllocator *allocator, void *message)
{
	protobuf_c_message_free_unpacked(message, allocator);
}

void *
protobuf_c_setters_grow(ProtobufCAllocator *allocator, void *array, size_t n, size_t more, size_t size)
{
	void *rv;

	if (more > (size_t) -1 / size - n)
		return NULL;
	if (allocator == NULL)
		return realloc(array, (n + more) * size);
	rv = do_alloc(allocator, (n + more) * size);
	if (rv != NULL) {
		if (n != 0)
			memcpy(rv, array, n * size);
		do_free(allocator, array);
	}
	return rv;
}
