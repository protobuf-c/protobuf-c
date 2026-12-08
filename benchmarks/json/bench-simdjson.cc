/*
 * Benchmark of a protobuf-c <- simdjson converter (the reading half of
 * protobuf-c-yyjson.c, ported to simdjson's DOM API), in the output format of
 * bench-c.
 *
 *   bench-simdjson [-n ITERATIONS] FILE.jsonl
 *
 *   read-parse-only  dom::parser::parse() of every line (one parser reused): no message
 *   read-line        parse() + conversion to a ProtobufCMessage + free of the message
 *
 * Before the timing, the first lines are read with the reader of
 * protobuf-c-text-formats too: the messages must be equal.
 */
#include <cerrno>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <protobuf-c/protobuf-c.h>
#include <protobuf-c/protobuf-c-json.h>
#include "simdjson.h"
extern "C" {
#include "bench/bench.pb-c.h"
}

using namespace simdjson;
using simdjson::dom::element_type;
typedef dom::element Val;

static double
now(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec * 1e-9;
}

static void
die(const char *what)
{
	fprintf(stderr, "bench-simdjson: %s\n", what);
	exit(1);
}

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


/* A NUL terminated copy of a string value (a short one on the stack). */
struct Cstr {
	char buf[128];
	std::string big;
	const char *s;
	explicit Cstr(std::string_view v) {
		if (v.size() < sizeof buf) {
			memcpy(buf, v.data(), v.size());
			buf[v.size()] = 0;
			s = buf;
		} else {
			big.assign(v.data(), v.size());
			s = big.c_str();
		}
	}
};

static inline element_type ty(Val v) { return v.type(); }

static int
get_int64(Val v, int64_t *out)
{
	switch (ty(v)) {
	case element_type::INT64:
		*out = v.get_int64().value_unsafe();
		return 1;
	case element_type::UINT64: {
		uint64_t u = v.get_uint64().value_unsafe();

		if (u > (uint64_t) INT64_MAX)
			return 0;
		*out = (int64_t) u;
		return 1;
	}
	case element_type::DOUBLE: {
		double d = v.get_double().value_unsafe();

		if (d != floor(d) || d < -9.2233720368547758e18 || d >= 9.2233720368547758e18)
			return 0;
		*out = (int64_t) d;
		return 1;
	}
	case element_type::STRING: {
		char *end;
		Cstr c(v.get_string().value_unsafe());

		errno = 0;
		*out = strtoll(c.s, &end, 10);
		return errno == 0 && end != c.s && *end == '\0';
	}
	default:
		return 0;
	}
}

static int
get_uint64(Val v, uint64_t *out)
{
	switch (ty(v)) {
	case element_type::UINT64:
		*out = v.get_uint64().value_unsafe();
		return 1;
	case element_type::INT64: {
		int64_t i = v.get_int64().value_unsafe();

		if (i < 0)
			return 0;
		*out = (uint64_t) i;
		return 1;
	}
	case element_type::DOUBLE: {
		double d = v.get_double().value_unsafe();

		if (d != floor(d) || d < 0 || d >= 1.8446744073709552e19)
			return 0;
		*out = (uint64_t) d;
		return 1;
	}
	case element_type::STRING: {
		char *end;
		Cstr c(v.get_string().value_unsafe());

		if (*c.s == '-')
			return 0;
		errno = 0;
		*out = strtoull(c.s, &end, 10);
		return errno == 0 && end != c.s && *end == '\0';
	}
	default:
		return 0;
	}
}

static int
get_double(Val v, double *out)
{
	switch (ty(v)) {
	case element_type::DOUBLE:
		*out = v.get_double().value_unsafe();
		return 1;
	case element_type::INT64:
		*out = (double) v.get_int64().value_unsafe();
		return 1;
	case element_type::UINT64:
		*out = (double) v.get_uint64().value_unsafe();
		return 1;
	case element_type::STRING: {
		Cstr c(v.get_string().value_unsafe());
		char *end;

		if (strcmp(c.s, "NaN") == 0) {
			*out = NAN;
			return 1;
		}
		if (strcmp(c.s, "Infinity") == 0 || strcmp(c.s, "-Infinity") == 0) {
			*out = c.s[0] == '-' ? -INFINITY : INFINITY;
			return 1;
		}
		*out = strtod(c.s, &end);
		return end != c.s && *end == '\0';
	}
	default:
		return 0;
	}
}

static ProtobufCMessage *object_to_message(const ProtobufCMessageDescriptor *d, dom::object obj);

static int
store_element(const ProtobufCFieldDescriptor *f, Val v, void *dest)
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
		if (ty(v) != element_type::BOOL)
			return 0;
		*(protobuf_c_boolean *) dest = v.get_bool().value_unsafe();
		return 1;
	case PROTOBUF_C_TYPE_ENUM: {
		int32_t x;

		if (ty(v) == element_type::STRING) {
			Cstr c(v.get_string().value_unsafe());
			const ProtobufCEnumValue *ev = f->descriptor == NULL ? NULL :
				protobuf_c_enum_descriptor_get_value_by_name(
					(const ProtobufCEnumDescriptor *) f->descriptor, c.s);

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

		if (ty(v) != element_type::STRING)
			return 0;
		std::string_view sv = v.get_string().value_unsafe();
		n = sv.size();
		s = (char *) malloc(n + 1);
		if (s == NULL)
			return 0;
		memcpy(s, sv.data(), n);
		s[n] = 0;
		*(char **) dest = s;
		return 1;
	}
	case PROTOBUF_C_TYPE_BYTES: {
		ProtobufCBinaryData *bd = (ProtobufCBinaryData *) dest;
		uint8_t *data;
		long len;

		if (ty(v) != element_type::STRING)
			return 0;
		std::string_view sv = v.get_string().value_unsafe();
		data = (uint8_t *) malloc(sv.size() / 4 * 3 + 3);
		if (data == NULL)
			return 0;
		len = base64_decode(sv.data(), sv.size(), data);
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

		if (ty(v) != element_type::OBJECT || f->descriptor == NULL)
			return 0;
		m = object_to_message((const ProtobufCMessageDescriptor *) f->descriptor,
				      v.get_object().value_unsafe());
		if (m == NULL)
			return 0;
		*(ProtobufCMessage **) dest = m;
		return 1;
	}
	}
	return 0;
}

static int
store_key(const ProtobufCFieldDescriptor *kf, std::string_view key, void *dest)
{
	if (kf->type == PROTOBUF_C_TYPE_BOOL) {
		if (key == "true")
			*(protobuf_c_boolean *) dest = 1;
		else if (key == "false")
			*(protobuf_c_boolean *) dest = 0;
		else
			return 0;
		return 1;
	}
	/* a string, or an integer in a string: through a value */
	if (kf->type == PROTOBUF_C_TYPE_STRING) {
		char *s = (char *) malloc(key.size() + 1);

		if (s == NULL)
			return 0;
		memcpy(s, key.data(), key.size());
		s[key.size()] = 0;
		*(char **) dest = s;
		return 1;
	}
	{
		Cstr c(key);
		char *end;

		switch (kf->type) {
		case PROTOBUF_C_TYPE_UINT32: case PROTOBUF_C_TYPE_FIXED32: {
			uint64_t u;
			uint32_t x;

			errno = 0;
			u = strtoull(c.s, &end, 10);
			if (errno || end == c.s || *end || u > UINT32_MAX)
				return 0;
			x = (uint32_t) u;
			memcpy(dest, &x, 4);
			return 1;
		}
		case PROTOBUF_C_TYPE_UINT64: case PROTOBUF_C_TYPE_FIXED64: {
			uint64_t u;

			errno = 0;
			u = strtoull(c.s, &end, 10);
			if (errno || end == c.s || *end)
				return 0;
			memcpy(dest, &u, 8);
			return 1;
		}
		case PROTOBUF_C_TYPE_INT32: case PROTOBUF_C_TYPE_SINT32: case PROTOBUF_C_TYPE_SFIXED32: {
			int64_t i;
			int32_t x;

			errno = 0;
			i = strtoll(c.s, &end, 10);
			if (errno || end == c.s || *end || i < INT32_MIN || i > INT32_MAX)
				return 0;
			x = (int32_t) i;
			memcpy(dest, &x, 4);
			return 1;
		}
		default: {
			int64_t i;

			errno = 0;
			i = strtoll(c.s, &end, 10);
			if (errno || end == c.s || *end)
				return 0;
			memcpy(dest, &i, 8);
			return 1;
		}
		}
	}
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

static ProtobufCMessage *
new_message(const ProtobufCMessageDescriptor *d)
{
	ProtobufCMessage *m = (ProtobufCMessage *) malloc(d->sizeof_message);

	if (m == NULL)
		return NULL;
	protobuf_c_message_init(d, m);
	return m;
}

static int
store_field(ProtobufCMessage *m, const ProtobufCFieldDescriptor *f, Val v)
{
	char *member = (char *) m + f->offset;
	char *q = (char *) m + f->quantifier_offset;

	if (ty(v) == element_type::NULL_VALUE)
		return 1;
	if (f->label == PROTOBUF_C_LABEL_REPEATED) {
		size_t n, elt = element_size(f), idx;
		char *data;

		if (f->flags & PROTOBUF_C_FIELD_FLAG_MAP) {
			const ProtobufCMessageDescriptor *ed = (const ProtobufCMessageDescriptor *) f->descriptor;
			const ProtobufCFieldDescriptor *kf = NULL, *vf = NULL;
			ProtobufCMessage **entries;
			unsigned i;

			for (i = 0; ed != NULL && i < ed->n_fields; i++) {
				if (ed->fields[i].id == 1)
					kf = ed->fields + i;
				else if (ed->fields[i].id == 2)
					vf = ed->fields + i;
			}
			if (ty(v) != element_type::OBJECT || kf == NULL || vf == NULL)
				return 0;
			dom::object o = v.get_object().value_unsafe();
			n = o.size();
			entries = (ProtobufCMessage **) calloc(n ? n : 1, sizeof *entries);
			if (entries == NULL)
				return 0;
			*(ProtobufCMessage ***) member = entries;
			idx = 0;
			for (auto kv : o) {
				ProtobufCMessage *em = new_message(ed);

				if (em == NULL)
					return 0;
				entries[idx] = em;
				*(size_t *) q = idx + 1;
				if (!store_key(kf, kv.key, (char *) em + kf->offset) ||
				    (ty(kv.value) != element_type::NULL_VALUE &&
				     !store_element(vf, kv.value, (char *) em + vf->offset)))
					return 0;
				idx++;
			}
			return 1;
		}
		if (ty(v) != element_type::ARRAY)
			return 0;
		dom::array a = v.get_array().value_unsafe();
		n = a.size();
		if (n == 0)
			return 1;
		data = (char *) calloc(n, elt);
		if (data == NULL)
			return 0;
		*(char **) member = data;
		idx = 0;
		for (Val e : a) {
			if (!store_element(f, e, data + idx * elt))
				return 0;
			*(size_t *) q = ++idx;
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
object_to_message(const ProtobufCMessageDescriptor *d, dom::object obj)
{
	ProtobufCMessage *m = new_message(d);

	if (m == NULL)
		return NULL;
	for (auto kv : obj) {
		const ProtobufCFieldDescriptor *f = find_field(d, kv.key.data(), kv.key.size());

		if (f != NULL && !store_field(m, f, kv.value)) {
			protobuf_c_message_free_unpacked(m, NULL);
			return NULL;
		}
	}
	return m;
}

static ProtobufCMessage *
from_simdjson(const ProtobufCMessageDescriptor *d, Val v)
{
	if (ty(v) != element_type::OBJECT)
		return NULL;
	return object_to_message(d, v.get_object().value_unsafe());
}

static char *
read_file(const char *path, size_t *len_out)
{
	FILE *f = fopen(path, "rb");
	size_t cap = 1 << 20, len = 0, n;
	char *buf = (char *) malloc(cap + SIMDJSON_PADDING);

	if (!f) { perror(path); exit(1); }
	while ((n = fread(buf + len, 1, cap - len, f)) > 0) {
		len += n;
		if (len == cap) {
			cap *= 2;
			buf = (char *) realloc(buf, cap + SIMDJSON_PADDING);
		}
	}
	fclose(f);
	memset(buf + len, 0, SIMDJSON_PADDING);
	*len_out = len;
	return buf;
}

struct Line { const char *p; size_t n; };

static void
report(const char *test, size_t bytes, size_t msgs, double secs)
{
	printf("simdjson+protobuf-c\t%s\t%zu\t%zu\t%.6f\t%.1f\t%.0f\n", test, bytes, msgs,
	       secs, bytes / secs / 1e6, msgs / secs);
	fflush(stdout);
}

static int
same_message(const ProtobufCMessage *a, const ProtobufCMessage *b)
{
	size_t na = protobuf_c_message_get_packed_size(a), nb = protobuf_c_message_get_packed_size(b);
	uint8_t *pa = (uint8_t *) malloc(na + 1), *pb = (uint8_t *) malloc(nb + 1);
	int same;

	protobuf_c_message_pack(a, pa);
	protobuf_c_message_pack(b, pb);
	same = na == nb && memcmp(pa, pb, na) == 0;
	free(pa);
	free(pb);
	return same;
}

static protobuf_c_boolean
keep_message(const ProtobufCMessage *m, void *user_data)
{
	size_t n = protobuf_c_message_get_packed_size(m);
	uint8_t *buf = (uint8_t *) malloc(n + 1);

	protobuf_c_message_pack(m, buf);
	*(ProtobufCMessage **) user_data = protobuf_c_message_unpack(m->descriptor, NULL, n, buf);
	free(buf);
	return 1;
}

static ProtobufCMessage *
read_with_library(const char *p, size_t n)
{
	ProtobufCJsonReaderOptions o = PROTOBUF_C_JSON_READER_OPTIONS_INIT;
	ProtobufCMessage *result = NULL;
	ProtobufCJsonReader *r;

	o.descriptor = &bench__record__descriptor;
	o.on_message = keep_message;
	o.user_data = &result;
	r = protobuf_c_json_reader_new(&o);
	if (!r || !protobuf_c_json_reader_feed(r, p, n) || !protobuf_c_json_reader_finish(r)) {
		if (r)
			protobuf_c_json_reader_free(r);
		return NULL;
	}
	protobuf_c_json_reader_free(r);
	return result;
}

int
main(int argc, char **argv)
{
	int iters = 5, ai = 1;
	size_t len, nlines = 0, cap = 1024, i, t;
	char *data;
	Line *lines = (Line *) malloc(cap * sizeof *lines);
	const char *p, *end;
	dom::parser parser;

	if (argc > 2 && !strcmp(argv[1], "-n")) { iters = atoi(argv[2]); ai = 3; }
	if (argc != ai + 1 || iters < 1) {
		fprintf(stderr, "usage: bench-simdjson [-n ITERATIONS] FILE.jsonl\n");
		return 2;
	}
	data = read_file(argv[ai], &len);
	for (p = data, end = data + len; p < end;) {
		const char *nl = (const char *) memchr(p, '\n', (size_t) (end - p));
		size_t n = nl ? (size_t) (nl - p) : (size_t) (end - p);

		if (n > 0) {
			if (nlines == cap)
				lines = (Line *) realloc(lines, (cap *= 2) * sizeof *lines);
			lines[nlines].p = p;
			lines[nlines].n = n;
			nlines++;
		}
		p += n + 1;
	}

	for (i = 0; i < nlines && i < 2000; i++) {
		Val root;
		ProtobufCMessage *m, *ref;

		if (parser.parse(lines[i].p, lines[i].n, false).get(root))
			die("simdjson cannot parse a line");
		m = from_simdjson(&bench__record__descriptor, root);
		if (!m) die("conversion failed");
		ref = read_with_library(lines[i].p, lines[i].n);
		if (!ref || !same_message(ref, m)) {
			fprintf(stderr, "bench-simdjson: line %zu differs from the library's reader\n", i + 1);
			return 1;
		}
		protobuf_c_message_free_unpacked(ref, NULL);
		protobuf_c_message_free_unpacked(m, NULL);
	}

	double best;

	best = 1e30;
	for (t = 0; t < (size_t) iters; t++) {
		double t0 = now(), dt;

		for (i = 0; i < nlines; i++) {
			Val root;

			if (parser.parse(lines[i].p, lines[i].n, false).get(root))
				die("parse failed");
		}
		dt = now() - t0;
		if (dt < best) best = dt;
	}
	report("read-parse-only", len, nlines, best);

	best = 1e30;
	for (t = 0; t < (size_t) iters; t++) {
		double t0 = now(), dt;

		for (i = 0; i < nlines; i++) {
			Val root;
			ProtobufCMessage *m;

			if (parser.parse(lines[i].p, lines[i].n, false).get(root))
				die("parse failed");
			m = from_simdjson(&bench__record__descriptor, root);
			if (!m) die("conversion failed");
			protobuf_c_message_free_unpacked(m, NULL);
		}
		dt = now() - t0;
		if (dt < best) best = dt;
	}
	report("read-line", len, nlines, best);
	return 0;
}
