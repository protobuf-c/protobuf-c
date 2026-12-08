/* ProtobufCMessage <-> yyjson: see protobuf-c-yyjson.h. */
#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <protobuf-c/protobuf-c-text-write-helpers.h>
#include "protobuf-c-yyjson.h"

/* ------------------------------------------------------------------ */
/* message -> yyjson */

static size_t
element_size(const ProtobufCFieldDescriptor *f)
{
	switch (f->type) {
	case PROTOBUF_C_TYPE_INT32: case PROTOBUF_C_TYPE_SINT32:
	case PROTOBUF_C_TYPE_SFIXED32: case PROTOBUF_C_TYPE_UINT32:
	case PROTOBUF_C_TYPE_FIXED32: case PROTOBUF_C_TYPE_FLOAT:
	case PROTOBUF_C_TYPE_ENUM:
		return 4;
	case PROTOBUF_C_TYPE_INT64: case PROTOBUF_C_TYPE_SINT64:
	case PROTOBUF_C_TYPE_SFIXED64: case PROTOBUF_C_TYPE_UINT64:
	case PROTOBUF_C_TYPE_FIXED64: case PROTOBUF_C_TYPE_DOUBLE:
		return 8;
	case PROTOBUF_C_TYPE_BOOL:
		return sizeof(protobuf_c_boolean);
	case PROTOBUF_C_TYPE_BYTES:
		return sizeof(ProtobufCBinaryData);
	default:
		return sizeof(void *);
	}
}

static int
is_signed_type(ProtobufCType t)
{
	return t == PROTOBUF_C_TYPE_INT32 || t == PROTOBUF_C_TYPE_SINT32 ||
	       t == PROTOBUF_C_TYPE_SFIXED32 || t == PROTOBUF_C_TYPE_INT64 ||
	       t == PROTOBUF_C_TYPE_SINT64 || t == PROTOBUF_C_TYPE_SFIXED64;
}

static int
is_32bit_type(ProtobufCType t)
{
	return t == PROTOBUF_C_TYPE_INT32 || t == PROTOBUF_C_TYPE_SINT32 ||
	       t == PROTOBUF_C_TYPE_SFIXED32 || t == PROTOBUF_C_TYPE_UINT32 ||
	       t == PROTOBUF_C_TYPE_FIXED32;
}

/* The JSON name of a field: its json_name, or the name in lowerCamelCase, as
 * protoc derives it. Written to `buf` (at least strlen(name) + 1 bytes) when
 * it has to be made; returns the length. */
static size_t
json_name_of(const ProtobufCFieldDescriptor *f, const char **name, char *buf)
{
	const char *n = f->name;
	size_t o = 0;
	int up = 0;

	if (f->json_name != NULL) {
		*name = f->json_name;
		return strlen(f->json_name);
	}
	for (; *n != '\0'; n++) {
		char c = *n;

		if (c == '_') {
			up = 1;
			continue;
		}
		if (up && c >= 'a' && c <= 'z')
			c = (char) (c - 'a' + 'A');
		up = 0;
		buf[o++] = c;
	}
	buf[o] = 0;
	*name = buf;
	return o;
}

static yyjson_mut_val *message_to_mut(yyjson_mut_doc *doc, const ProtobufCMessage *m);

static yyjson_mut_val *
element_to_mut(yyjson_mut_doc *doc, const ProtobufCFieldDescriptor *f, const void *p)
{
	char t[PROTOBUF_C_TEXT_INT_SIZE];

	switch (f->type) {
	case PROTOBUF_C_TYPE_INT32: case PROTOBUF_C_TYPE_SINT32:
	case PROTOBUF_C_TYPE_SFIXED32: {
		int32_t v;

		memcpy(&v, p, 4);
		return yyjson_mut_sint(doc, v);
	}
	case PROTOBUF_C_TYPE_UINT32: case PROTOBUF_C_TYPE_FIXED32: {
		uint32_t v;

		memcpy(&v, p, 4);
		return yyjson_mut_uint(doc, v);
	}
	case PROTOBUF_C_TYPE_INT64: case PROTOBUF_C_TYPE_SINT64:
	case PROTOBUF_C_TYPE_SFIXED64: {
		int64_t v;

		memcpy(&v, p, 8);
		return yyjson_mut_strncpy(doc, t, protobuf_c_text_write_int64(t, v));
	}
	case PROTOBUF_C_TYPE_UINT64: case PROTOBUF_C_TYPE_FIXED64: {
		uint64_t v;

		memcpy(&v, p, 8);
		return yyjson_mut_strncpy(doc, t, protobuf_c_text_write_uint64(t, v));
	}
	case PROTOBUF_C_TYPE_FLOAT: {
		float v;

		memcpy(&v, p, 4);
		return yyjson_mut_real(doc, (double) v);
	}
	case PROTOBUF_C_TYPE_DOUBLE: {
		double v;

		memcpy(&v, p, 8);
		if (isnan(v))
			return yyjson_mut_str(doc, "NaN");
		if (isinf(v))
			return yyjson_mut_str(doc, v < 0 ? "-Infinity" : "Infinity");
		return yyjson_mut_real(doc, v);
	}
	case PROTOBUF_C_TYPE_BOOL:
		return yyjson_mut_bool(doc, *(const protobuf_c_boolean *) p != 0);
	case PROTOBUF_C_TYPE_ENUM: {
		int32_t v;
		const ProtobufCEnumValue *ev;

		memcpy(&v, p, 4);
		ev = f->descriptor != NULL ?
			protobuf_c_enum_descriptor_get_value(f->descriptor, v) : NULL;
		return ev != NULL ? yyjson_mut_str(doc, ev->name) : yyjson_mut_sint(doc, v);
	}
	case PROTOBUF_C_TYPE_STRING: {
		const char *s = *(const char *const *) p;

		return s != NULL ? yyjson_mut_strn(doc, s, strlen(s)) : yyjson_mut_str(doc, "");
	}
	case PROTOBUF_C_TYPE_BYTES: {
		const ProtobufCBinaryData *bd = p;
		char *b = malloc(PROTOBUF_C_TEXT_BASE64_SIZE(bd->len));
		yyjson_mut_val *v;

		if (b == NULL)
			return NULL;
		v = yyjson_mut_strncpy(doc, b, protobuf_c_text_write_base64(b, bd->data, bd->len));
		free(b);
		return v;
	}
	case PROTOBUF_C_TYPE_MESSAGE: {
		const ProtobufCMessage *m = *(const ProtobufCMessage *const *) p;

		return m != NULL ? message_to_mut(doc, m) : yyjson_mut_obj(doc);
	}
	}
	return NULL;
}

static yyjson_mut_val *
map_to_mut(yyjson_mut_doc *doc, const ProtobufCMessage *m, const ProtobufCFieldDescriptor *f)
{
	size_t n = *(const size_t *) ((const char *) m + f->quantifier_offset), i;
	const ProtobufCMessage *const *entries =
		*(const ProtobufCMessage *const *const *) ((const char *) m + f->offset);
	const ProtobufCMessageDescriptor *ed = f->descriptor;
	const ProtobufCFieldDescriptor *kf = NULL, *vf = NULL;
	yyjson_mut_val *obj = yyjson_mut_obj(doc);
	unsigned k;

	for (k = 0; ed != NULL && k < ed->n_fields; k++) {
		if (ed->fields[k].id == 1)
			kf = ed->fields + k;
		else if (ed->fields[k].id == 2)
			vf = ed->fields + k;
	}
	if (obj == NULL || kf == NULL || vf == NULL)
		return NULL;
	for (i = 0; i < n; i++) {
		const char *kp = (const char *) entries[i] + kf->offset;
		yyjson_mut_val *key, *val;
		char t[PROTOBUF_C_TEXT_INT_SIZE];
		size_t tn;

		if (kf->type == PROTOBUF_C_TYPE_STRING) {
			const char *s = *(const char *const *) kp;

			key = yyjson_mut_strn(doc, s != NULL ? s : "", s != NULL ? strlen(s) : 0);
		} else if (kf->type == PROTOBUF_C_TYPE_BOOL) {
			key = yyjson_mut_str(doc, *(const protobuf_c_boolean *) kp ? "true" : "false");
		} else if (is_signed_type(kf->type)) {
			int64_t v;

			if (is_32bit_type(kf->type)) {
				int32_t v32;

				memcpy(&v32, kp, 4);
				v = v32;
			} else {
				memcpy(&v, kp, 8);
			}
			tn = protobuf_c_text_write_int64(t, v);
			key = yyjson_mut_strncpy(doc, t, tn);
		} else {
			uint64_t v;

			if (is_32bit_type(kf->type)) {
				uint32_t v32;

				memcpy(&v32, kp, 4);
				v = v32;
			} else {
				memcpy(&v, kp, 8);
			}
			tn = protobuf_c_text_write_uint64(t, v);
			key = yyjson_mut_strncpy(doc, t, tn);
		}
		val = element_to_mut(doc, vf, (const char *) entries[i] + vf->offset);
		if (key == NULL || val == NULL || !yyjson_mut_obj_add(obj, key, val))
			return NULL;
	}
	return obj;
}

static int
is_zero(const ProtobufCFieldDescriptor *f, const void *p)
{
	switch (f->type) {
	case PROTOBUF_C_TYPE_BOOL:
		return *(const protobuf_c_boolean *) p == 0;
	case PROTOBUF_C_TYPE_ENUM: case PROTOBUF_C_TYPE_SINT32: case PROTOBUF_C_TYPE_INT32:
	case PROTOBUF_C_TYPE_UINT32: case PROTOBUF_C_TYPE_SFIXED32: case PROTOBUF_C_TYPE_FIXED32:
		return *(const uint32_t *) p == 0;
	case PROTOBUF_C_TYPE_SINT64: case PROTOBUF_C_TYPE_INT64: case PROTOBUF_C_TYPE_UINT64:
	case PROTOBUF_C_TYPE_SFIXED64: case PROTOBUF_C_TYPE_FIXED64:
		return *(const uint64_t *) p == 0;
	case PROTOBUF_C_TYPE_FLOAT:
		return *(const float *) p == 0;
	case PROTOBUF_C_TYPE_DOUBLE:
		return *(const double *) p == 0;
	case PROTOBUF_C_TYPE_STRING:
		return *(const char *const *) p == NULL || **(const char *const *) p == '\0';
	case PROTOBUF_C_TYPE_BYTES:
		return ((const ProtobufCBinaryData *) p)->len == 0;
	case PROTOBUF_C_TYPE_MESSAGE:
		return *(const void *const *) p == NULL;
	}
	return 1;
}

/* Is the (not repeated) field `f` of `m` to be written? */
static int
is_present(const ProtobufCMessage *m, const ProtobufCFieldDescriptor *f)
{
	const char *member = (const char *) m + f->offset;
	const char *q = (const char *) m + f->quantifier_offset;
	int ptr_type = f->type == PROTOBUF_C_TYPE_MESSAGE || f->type == PROTOBUF_C_TYPE_STRING;

	if (f->label == PROTOBUF_C_LABEL_REQUIRED)
		return 1;
	if (f->flags & PROTOBUF_C_FIELD_FLAG_ONEOF) {
		if (*(const uint32_t *) q != f->id)
			return 0;
		return !ptr_type || *(const void *const *) member != NULL;
	}
	if (f->label == PROTOBUF_C_LABEL_OPTIONAL) {
		if (ptr_type)
			return *(const void *const *) member != NULL &&
			       *(const void *const *) member != f->default_value;
		return *(const protobuf_c_boolean *) q != 0;
	}
	return !is_zero(f, member);
}

static yyjson_mut_val *
message_to_mut(yyjson_mut_doc *doc, const ProtobufCMessage *m)
{
	const ProtobufCMessageDescriptor *d = m->descriptor;
	yyjson_mut_val *obj = yyjson_mut_obj(doc);
	unsigned i;

	if (obj == NULL)
		return NULL;
	for (i = 0; i < d->n_fields; i++) {
		const ProtobufCFieldDescriptor *f = d->fields + i;
		char kbuf[128];
		const char *key;
		size_t klen = json_name_of(f, &key, kbuf);
		yyjson_mut_val *v;

		if (f->label == PROTOBUF_C_LABEL_REPEATED) {
			size_t n = *(const size_t *) ((const char *) m + f->quantifier_offset), j;
			const char *data = *(const char *const *) ((const char *) m + f->offset);
			size_t elt = element_size(f);

			if (n == 0)
				continue;
			if (f->flags & PROTOBUF_C_FIELD_FLAG_MAP) {
				v = map_to_mut(doc, m, f);
			} else {
				v = yyjson_mut_arr(doc);
				for (j = 0; v != NULL && j < n; j++) {
					yyjson_mut_val *e = element_to_mut(doc, f, data + j * elt);

					if (e == NULL || !yyjson_mut_arr_append(v, e))
						v = NULL;
				}
			}
		} else {
			if (!is_present(m, f))
				continue;
			v = element_to_mut(doc, f, (const char *) m + f->offset);
		}
		if (v == NULL)
			return NULL;
		if (f->json_name != NULL) {	/* static: not copied */
			if (!yyjson_mut_obj_add_val(doc, obj, key, v))
				return NULL;
		} else if (!yyjson_mut_obj_add(obj, yyjson_mut_strncpy(doc, key, klen), v)) {
			return NULL;
		}
	}
	return obj;
}

yyjson_mut_val *
protobuf_c_to_yyjson_mut(yyjson_mut_doc *doc, const ProtobufCMessage *message)
{
	return message_to_mut(doc, message);
}

yyjson_val *
protobuf_c_to_yyjson(const ProtobufCMessage *message, yyjson_doc **doc_out)
{
	yyjson_mut_doc *md = yyjson_mut_doc_new(NULL);
	yyjson_mut_val *root;
	yyjson_doc *doc;

	if (md == NULL)
		return NULL;
	root = message_to_mut(md, message);
	if (root == NULL) {
		yyjson_mut_doc_free(md);
		return NULL;
	}
	yyjson_mut_doc_set_root(md, root);
	doc = yyjson_mut_doc_imut_copy(md, NULL);
	yyjson_mut_doc_free(md);
	if (doc == NULL)
		return NULL;
	*doc_out = doc;
	return yyjson_doc_get_root(doc);
}

/* ------------------------------------------------------------------ */
/* yyjson -> message */

static const int8_t b64_table[256] = {
	-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
	-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
	-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 62, -1, 62, -1, 63,
	52, 53, 54, 55, 56, 57, 58, 59, 60, 61, -1, -1, -1, -1, -1, -1,
	-1,  0,  1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14,
	15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, -1, -1, -1, -1, 63,
	-1, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40,
	41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, -1, -1, -1, -1, -1,
};

/* Standard or URL-safe base64, padded or not, into `out` (3/4 of n + 3
 * bytes). Returns the length, -1 if it is not base64. */
static long
base64_decode(const char *s, size_t n, uint8_t *out)
{
	size_t o = 0, i = 0;

	while (n > 0 && s[n - 1] == '=')
		n--;
	if (n % 4 == 1)
		return -1;
	for (; i + 4 <= n; i += 4) {
		int a = b64_table[(unsigned char) s[i] & 0x7f], b = b64_table[(unsigned char) s[i + 1] & 0x7f];
		int c = b64_table[(unsigned char) s[i + 2] & 0x7f], d = b64_table[(unsigned char) s[i + 3] & 0x7f];

		if (((a | b | c | d) < 0) || ((unsigned char) s[i] | (unsigned char) s[i + 1] |
					      (unsigned char) s[i + 2] | (unsigned char) s[i + 3]) & 0x80)
			return -1;
		out[o] = (uint8_t) ((a << 2) | (b >> 4));
		out[o + 1] = (uint8_t) ((b << 4) | (c >> 2));
		out[o + 2] = (uint8_t) ((c << 6) | d);
		o += 3;
	}
	if (n - i >= 2) {
		int a = b64_table[(unsigned char) s[i] & 0x7f], b = b64_table[(unsigned char) s[i + 1] & 0x7f];

		if (a < 0 || b < 0)
			return -1;
		out[o++] = (uint8_t) ((a << 2) | (b >> 4));
		if (n - i == 3) {
			int c = b64_table[(unsigned char) s[i + 2] & 0x7f];

			if (c < 0)
				return -1;
			out[o++] = (uint8_t) ((b << 4) | (c >> 2));
		}
	}
	return (long) o;
}

static int
get_int64(yyjson_val *v, int64_t *out)
{
	if (yyjson_is_sint(v) || yyjson_is_uint(v)) {
		if (yyjson_is_uint(v) && yyjson_get_uint(v) > (uint64_t) INT64_MAX)
			return 0;
		*out = yyjson_get_sint(v);
		return 1;
	}
	if (yyjson_is_real(v)) {
		double d = yyjson_get_real(v);

		if (d != floor(d) || d < -9.2233720368547758e18 || d >= 9.2233720368547758e18)
			return 0;
		*out = (int64_t) d;
		return 1;
	}
	if (yyjson_is_str(v)) {
		char *end;
		const char *s = yyjson_get_str(v);

		errno = 0;
		*out = strtoll(s, &end, 10);
		return errno == 0 && end != s && *end == '\0';
	}
	return 0;
}

static int
get_uint64(yyjson_val *v, uint64_t *out)
{
	if (yyjson_is_uint(v)) {
		*out = yyjson_get_uint(v);
		return 1;
	}
	if (yyjson_is_sint(v))
		return 0;	/* negative */
	if (yyjson_is_real(v)) {
		double d = yyjson_get_real(v);

		if (d != floor(d) || d < 0 || d >= 1.8446744073709552e19)
			return 0;
		*out = (uint64_t) d;
		return 1;
	}
	if (yyjson_is_str(v)) {
		char *end;
		const char *s = yyjson_get_str(v);

		if (*s == '-')
			return 0;
		errno = 0;
		*out = strtoull(s, &end, 10);
		return errno == 0 && end != s && *end == '\0';
	}
	return 0;
}

static int
get_double(yyjson_val *v, double *out)
{
	if (yyjson_is_num(v)) {
		*out = yyjson_get_num(v);
		return 1;
	}
	if (yyjson_is_str(v)) {
		const char *s = yyjson_get_str(v);
		char *end;

		if (strcmp(s, "NaN") == 0) {
			*out = NAN;
			return 1;
		}
		if (strcmp(s, "Infinity") == 0 || strcmp(s, "-Infinity") == 0) {
			*out = s[0] == '-' ? -INFINITY : INFINITY;
			return 1;
		}
		*out = strtod(s, &end);
		return end != s && *end == '\0';
	}
	return 0;
}

static ProtobufCMessage *object_to_message(const ProtobufCMessageDescriptor *d, yyjson_val *obj);

/* Stores the value `v` of field `f` at `dest` (an element). */
static int
store_element(const ProtobufCFieldDescriptor *f, yyjson_val *v, void *dest)
{
	switch (f->type) {
	case PROTOBUF_C_TYPE_INT32: case PROTOBUF_C_TYPE_SINT32: case PROTOBUF_C_TYPE_SFIXED32: {
		int64_t i;
		int32_t x;

		if (!get_int64(v, &i) || i < INT32_MIN || i > INT32_MAX)
			return 0;
		x = (int32_t) i;
		memcpy(dest, &x, 4);
		return 1;
	}
	case PROTOBUF_C_TYPE_UINT32: case PROTOBUF_C_TYPE_FIXED32: {
		uint64_t u;
		uint32_t x;

		if (!get_uint64(v, &u) || u > UINT32_MAX)
			return 0;
		x = (uint32_t) u;
		memcpy(dest, &x, 4);
		return 1;
	}
	case PROTOBUF_C_TYPE_INT64: case PROTOBUF_C_TYPE_SINT64: case PROTOBUF_C_TYPE_SFIXED64: {
		int64_t i;

		if (!get_int64(v, &i))
			return 0;
		memcpy(dest, &i, 8);
		return 1;
	}
	case PROTOBUF_C_TYPE_UINT64: case PROTOBUF_C_TYPE_FIXED64: {
		uint64_t u;

		if (!get_uint64(v, &u))
			return 0;
		memcpy(dest, &u, 8);
		return 1;
	}
	case PROTOBUF_C_TYPE_FLOAT: {
		double d;
		float x;

		if (!get_double(v, &d))
			return 0;
		x = (float) d;
		memcpy(dest, &x, 4);
		return 1;
	}
	case PROTOBUF_C_TYPE_DOUBLE: {
		double d;

		if (!get_double(v, &d))
			return 0;
		memcpy(dest, &d, 8);
		return 1;
	}
	case PROTOBUF_C_TYPE_BOOL:
		if (!yyjson_is_bool(v))
			return 0;
		*(protobuf_c_boolean *) dest = yyjson_get_bool(v);
		return 1;
	case PROTOBUF_C_TYPE_ENUM: {
		int32_t x;

		if (yyjson_is_str(v)) {
			const ProtobufCEnumValue *ev = f->descriptor == NULL ? NULL :
				protobuf_c_enum_descriptor_get_value_by_name(f->descriptor,
									     yyjson_get_str(v));

			if (ev == NULL)
				return 0;
			x = ev->value;
		} else {
			int64_t i;

			if (!get_int64(v, &i) || i < INT32_MIN || i > INT32_MAX)
				return 0;
			x = (int32_t) i;
		}
		memcpy(dest, &x, 4);
		return 1;
	}
	case PROTOBUF_C_TYPE_STRING: {
		size_t n;
		char *s;

		if (!yyjson_is_str(v))
			return 0;
		n = yyjson_get_len(v);
		s = malloc(n + 1);
		if (s == NULL)
			return 0;
		memcpy(s, yyjson_get_str(v), n);
		s[n] = 0;
		*(char **) dest = s;
		return 1;
	}
	case PROTOBUF_C_TYPE_BYTES: {
		ProtobufCBinaryData *bd = dest;
		size_t n;
		uint8_t *data;
		long len;

		if (!yyjson_is_str(v))
			return 0;
		n = yyjson_get_len(v);
		data = malloc(n / 4 * 3 + 3);
		if (data == NULL)
			return 0;
		len = base64_decode(yyjson_get_str(v), n, data);
		if (len < 0) {
			free(data);
			return 0;
		}
		bd->len = (size_t) len;
		bd->data = data;
		return 1;
	}
	case PROTOBUF_C_TYPE_MESSAGE: {
		ProtobufCMessage *m;

		if (!yyjson_is_obj(v) || f->descriptor == NULL)
			return 0;
		m = object_to_message(f->descriptor, v);
		if (m == NULL)
			return 0;
		*(ProtobufCMessage **) dest = m;
		return 1;
	}
	}
	return 0;
}

/* A map key (always a JSON string) as a field `kf` of an entry at `dest`. */
static int
store_key(const ProtobufCFieldDescriptor *kf, yyjson_val *key, void *dest)
{
	const char *s = yyjson_get_str(key);

	if (kf->type == PROTOBUF_C_TYPE_STRING)
		return store_element(kf, key, dest);
	if (kf->type == PROTOBUF_C_TYPE_BOOL) {
		if (strcmp(s, "true") == 0)
			*(protobuf_c_boolean *) dest = 1;
		else if (strcmp(s, "false") == 0)
			*(protobuf_c_boolean *) dest = 0;
		else
			return 0;
		return 1;
	}
	return store_element(kf, key, dest);	/* an integer in a string */
}

static const ProtobufCFieldDescriptor *
find_field(const ProtobufCMessageDescriptor *d, const char *name, size_t len)
{
	unsigned i;

	for (i = 0; i < d->n_fields; i++) {
		const ProtobufCFieldDescriptor *f = d->fields + i;
		char buf[128];
		const char *jn;

		if (json_name_of(f, &jn, buf) == len && memcmp(jn, name, len) == 0)
			return f;
		if (strncmp(f->name, name, len) == 0 && f->name[len] == '\0')
			return f;
	}
	return NULL;
}

static size_t
elt_size_of(const ProtobufCFieldDescriptor *f)
{
	return element_size(f);
}

static ProtobufCMessage *
new_message(const ProtobufCMessageDescriptor *d)
{
	ProtobufCMessage *m = malloc(d->sizeof_message);

	if (m == NULL)
		return NULL;
	protobuf_c_message_init(d, m);
	return m;
}

static int
store_field(ProtobufCMessage *m, const ProtobufCFieldDescriptor *f, yyjson_val *v)
{
	char *member = (char *) m + f->offset;
	char *q = (char *) m + f->quantifier_offset;

	if (yyjson_is_null(v))
		return 1;
	if (f->label == PROTOBUF_C_LABEL_REPEATED) {
		size_t n, elt = elt_size_of(f), idx, max;
		yyjson_val *e, *k;
		char *data;

		if (f->flags & PROTOBUF_C_FIELD_FLAG_MAP) {
			const ProtobufCMessageDescriptor *ed = f->descriptor;
			const ProtobufCFieldDescriptor *kf = NULL, *vf = NULL;
			ProtobufCMessage **entries;
			unsigned i;

			for (i = 0; ed != NULL && i < ed->n_fields; i++) {
				if (ed->fields[i].id == 1)
					kf = ed->fields + i;
				else if (ed->fields[i].id == 2)
					vf = ed->fields + i;
			}
			if (!yyjson_is_obj(v) || kf == NULL || vf == NULL)
				return 0;
			n = yyjson_obj_size(v);
			entries = calloc(n ? n : 1, sizeof *entries);
			if (entries == NULL)
				return 0;
			*(ProtobufCMessage ***) member = entries;
			idx = 0;
			yyjson_obj_foreach(v, idx, max, k, e) {
				ProtobufCMessage *em = new_message(ed);

				if (em == NULL)
					return 0;
				entries[idx] = em;
				*(size_t *) q = idx + 1;	/* freed with the rest if it fails */
				if (!store_key(kf, k, (char *) em + kf->offset) ||
				    (!yyjson_is_null(e) &&
				     !store_element(vf, e, (char *) em + vf->offset)))
					return 0;
			}
			return 1;
		}
		if (!yyjson_is_arr(v))
			return 0;
		n = yyjson_arr_size(v);
		if (n == 0)
			return 1;
		data = calloc(n, elt);
		if (data == NULL)
			return 0;
		*(char **) member = data;
		yyjson_arr_foreach(v, idx, max, e) {
			if (!store_element(f, e, data + idx * elt))
				return 0;
			*(size_t *) q = idx + 1;
		}
		return 1;
	}
	if (f->flags & PROTOBUF_C_FIELD_FLAG_ONEOF)
		*(uint32_t *) q = f->id;
	else if (f->label == PROTOBUF_C_LABEL_OPTIONAL &&
		 f->type != PROTOBUF_C_TYPE_STRING && f->type != PROTOBUF_C_TYPE_MESSAGE)
		*(protobuf_c_boolean *) q = 1;
	return store_element(f, v, member);
}

static ProtobufCMessage *
object_to_message(const ProtobufCMessageDescriptor *d, yyjson_val *obj)
{
	ProtobufCMessage *m = new_message(d);
	yyjson_val *k, *v;
	size_t idx, max;

	if (m == NULL)
		return NULL;
	yyjson_obj_foreach(obj, idx, max, k, v) {
		const ProtobufCFieldDescriptor *f = find_field(d, yyjson_get_str(k), yyjson_get_len(k));

		if (f != NULL && !store_field(m, f, v)) {
			protobuf_c_message_free_unpacked(m, NULL);
			return NULL;
		}
	}
	return m;
}

ProtobufCMessage *
protobuf_c_from_yyjson(const ProtobufCMessageDescriptor *descriptor, yyjson_val *value)
{
	if (!yyjson_is_obj(value))
		return NULL;
	return object_to_message(descriptor, value);
}

void
protobuf_c_message_free_yyjson(ProtobufCMessage *message)
{
	protobuf_c_message_free_unpacked(message, NULL);
}
