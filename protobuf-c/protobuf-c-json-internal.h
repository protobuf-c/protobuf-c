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
 * Shared by the JSON parser and printer (not installed): which messages are
 * well-known types with their own JSON form, and calendar arithmetic.
 */

#ifndef PROTOBUF_C_JSON_INTERNAL_H
#define PROTOBUF_C_JSON_INTERNAL_H

#include <stdint.h>
#include <string.h>

#include <protobuf-c/protobuf-c.h>

typedef enum {
	WKT_NONE = 0,		/* an ordinary message */
	WKT_EMPTY,		/* ordinary: {} */
	WKT_TIMESTAMP,		/* "2026-11-28T17:07:50.5Z" */
	WKT_DURATION,		/* "3.5s" */
	WKT_FIELD_MASK,		/* "userName,address.city" */
	WKT_WRAPPER,		/* the bare value of its `value` field */
	WKT_STRUCT,		/* any JSON object */
	WKT_VALUE,		/* any JSON value */
	WKT_LIST_VALUE,		/* any JSON array */
	WKT_ANY			/* {"@type": "...", ...} */
} JsonWkt;

static inline JsonWkt
json_wkt_kind(const ProtobufCMessageDescriptor *d)
{
	static const struct {
		const char *name;
		JsonWkt kind;
	} table[] = {
		{ "Empty", WKT_EMPTY },
		{ "Timestamp", WKT_TIMESTAMP },
		{ "Duration", WKT_DURATION },
		{ "FieldMask", WKT_FIELD_MASK },
		{ "DoubleValue", WKT_WRAPPER },
		{ "FloatValue", WKT_WRAPPER },
		{ "Int64Value", WKT_WRAPPER },
		{ "UInt64Value", WKT_WRAPPER },
		{ "Int32Value", WKT_WRAPPER },
		{ "UInt32Value", WKT_WRAPPER },
		{ "BoolValue", WKT_WRAPPER },
		{ "StringValue", WKT_WRAPPER },
		{ "BytesValue", WKT_WRAPPER },
		{ "Struct", WKT_STRUCT },
		{ "Value", WKT_VALUE },
		{ "ListValue", WKT_LIST_VALUE },
		{ "Any", WKT_ANY }
	};
	size_t i;

	if (d == NULL || d->name == NULL ||
	    strncmp(d->name, "google.protobuf.", 16) != 0)
		return WKT_NONE;
	for (i = 0; i < sizeof table / sizeof table[0]; i++)
		if (strcmp(d->name + 16, table[i].name) == 0)
			return table[i].kind;
	return WKT_NONE;
}

/* Whether a message of this kind is a JSON object (so that it can be the top
 * level value of a stream, and Any has "@type" among its members). */
static inline int
json_wkt_is_object(JsonWkt k)
{
	return k == WKT_NONE || k == WKT_EMPTY || k == WKT_STRUCT || k == WKT_ANY;
}

/* The field with this number and type in a well-known type, or NULL if the
 * descriptor is not shaped as expected. */
static inline const ProtobufCFieldDescriptor *
json_wkt_field(const ProtobufCMessageDescriptor *d, uint32_t id,
	       ProtobufCType type)
{
	unsigned i;

	for (i = 0; i < d->n_fields; i++)
		if (d->fields[i].id == id)
			return d->fields[i].type == type ? d->fields + i : NULL;
	return NULL;
}

#define JSON_MIN_TIMESTAMP_SECONDS (-62135596800LL)	/* 0001-01-01T00:00:00Z */
#define JSON_MAX_TIMESTAMP_SECONDS (253402300799LL)	/* 9999-12-31T23:59:59Z */
#define JSON_MAX_DURATION_SECONDS (315576000000LL)

/* Days since 1970-01-01 of a proleptic Gregorian date. */
static inline int64_t
json_days_from_civil(int64_t y, unsigned m, unsigned d)
{
	int64_t era;
	unsigned yoe, doy, doe;

	y -= m <= 2;
	era = (y >= 0 ? y : y - 399) / 400;
	yoe = (unsigned) (y - era * 400);
	doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
	doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	return era * 146097 + (int64_t) doe - 719468;
}

static inline void
json_civil_from_days(int64_t z, int64_t *y, unsigned *m, unsigned *d)
{
	int64_t era;
	unsigned doe, yoe, doy, mp;

	z += 719468;
	era = (z >= 0 ? z : z - 146096) / 146097;
	doe = (unsigned) (z - era * 146097);
	yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
	doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
	mp = (5 * doy + 2) / 153;
	*d = doy - (153 * mp + 2) / 5 + 1;
	*m = mp < 10 ? mp + 3 : mp - 9;
	*y = (int64_t) yoe + era * 400 + (*m <= 2);
}

#endif /* PROTOBUF_C_JSON_INTERNAL_H */
