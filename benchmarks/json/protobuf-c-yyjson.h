/*
 * ProtobufCMessage <-> yyjson, for the benchmark (not part of the library).
 *
 * The JSON is the canonical protobuf JSON, as far as the benchmark needs it:
 * lowerCamelCase names (the descriptor's json_name), 64-bit integers as
 * strings, bytes as base64, enums by name, maps as objects, fields with their
 * default value left out. NOT done: the well-known types (Timestamp, Any, ...),
 * fields represented as binary data, NaN and infinity of floats.
 */
#ifndef PROTOBUF_C_YYJSON_H
#define PROTOBUF_C_YYJSON_H

#include <protobuf-c/protobuf-c.h>
#include "yyjson.h"

/*
 * `message` as a yyjson value. The value lives in `*doc_out`, which the caller
 * releases with yyjson_doc_free(); NULL on failure. (A yyjson_val alone
 * cannot be freed, so the document is returned as well.)
 */
yyjson_val *protobuf_c_to_yyjson(const ProtobufCMessage *message, yyjson_doc **doc_out);

/*
 * The same, built in the mutable document `doc` (what a printer can write
 * without the copy to an immutable document). Strings of the message are
 * referenced, not copied: write the document before changing the message.
 * NULL on failure.
 */
yyjson_mut_val *protobuf_c_to_yyjson_mut(yyjson_mut_doc *doc, const ProtobufCMessage *message);

/*
 * A new message of `descriptor` from the object `value`. Unknown members are
 * ignored, null is the default. NULL if `value` does not fit the descriptor.
 * Free the result with protobuf_c_message_free_yyjson().
 */
ProtobufCMessage *protobuf_c_from_yyjson(const ProtobufCMessageDescriptor *descriptor,
					 yyjson_val *value);

void protobuf_c_message_free_yyjson(ProtobufCMessage *message);

#endif
