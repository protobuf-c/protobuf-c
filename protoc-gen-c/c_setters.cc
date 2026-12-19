// The mutation API of the generator option `setters`; see SETTERS.md.
//
// Everything is a static inline function in the header. A function of a field is
// <message>__<field>__<verb>; no verb here is one that a message has, as a field
// may be named like a nested message.

#include <map>
#include <string>

#include <google/protobuf/io/zero_copy_stream_impl_lite.h>

#include "c_field.h"
#include "c_helpers.h"
#include "c_setters.h"

namespace protobuf_c {

namespace {

using google::protobuf::Descriptor;
using google::protobuf::FieldDescriptor;
using google::protobuf::OneofDescriptor;
using Vars = std::map<std::string, std::string>;

// The type of the struct member: a string field with string_as_bytes is one of bytes.
FieldDescriptor::Type TypeOf(const FieldDescriptor* f) {
  if (f->type() == FieldDescriptor::TYPE_STRING &&
      f->options().GetExtension(pb_c_field).string_as_bytes())
    return FieldDescriptor::TYPE_BYTES;
  return f->type();
}

std::string CType(const FieldDescriptor* f) {
  switch (TypeOf(f)) {
    case FieldDescriptor::TYPE_SINT32:
    case FieldDescriptor::TYPE_SFIXED32:
    case FieldDescriptor::TYPE_INT32: return "int32_t";
    case FieldDescriptor::TYPE_SINT64:
    case FieldDescriptor::TYPE_SFIXED64:
    case FieldDescriptor::TYPE_INT64: return "int64_t";
    case FieldDescriptor::TYPE_UINT32:
    case FieldDescriptor::TYPE_FIXED32: return "uint32_t";
    case FieldDescriptor::TYPE_UINT64:
    case FieldDescriptor::TYPE_FIXED64: return "uint64_t";
    case FieldDescriptor::TYPE_FLOAT: return "float";
    case FieldDescriptor::TYPE_DOUBLE: return "double";
    case FieldDescriptor::TYPE_BOOL: return "protobuf_c_boolean";
    case FieldDescriptor::TYPE_ENUM:
      return FullNameToC(f->enum_type()->full_name(), f->enum_type()->file());
    default: return "";
  }
}

bool IsPointerType(const FieldDescriptor* f) {
  return TypeOf(f) == FieldDescriptor::TYPE_STRING ||
         TypeOf(f) == FieldDescriptor::TYPE_BYTES ||
         TypeOf(f) == FieldDescriptor::TYPE_MESSAGE;
}

// a scalar or bytes field whose presence is a has_ member
bool HasHasFlag(const FieldDescriptor* f) {
  return f->containing_oneof() == NULL && !f->is_repeated() &&
         TypeOf(f) != FieldDescriptor::TYPE_STRING &&
         TypeOf(f) != FieldDescriptor::TYPE_MESSAGE &&
         GetFieldLabel(f) == LABEL_OPTIONAL && FieldSyntax(f) == 2;
}

Vars MessageVars(const Descriptor* m) {
  Vars v;
  v["M"] = FullNameToC(m->full_name(), m->file());
  v["lc"] = FullNameToLower(m->full_name(), m->file());
  v["uc"] = FullNameToUpper(m->full_name(), m->file());
  return v;
}

Vars FieldVars(const FieldDescriptor* f) {
  Vars v = MessageVars(f->containing_type());
  v["f"] = FieldName(f);
  v["number"] = SimpleItoa(f->number());
  v["T"] = CType(f);
  // A field's default, which is static and never freed, and the statement that frees its value.
  if (TypeOf(f) == FieldDescriptor::TYPE_STRING) {
    if (f->has_default_value())
      v["def"] = FullNameToLower(f->full_name(), f->file()) + "__default_value";
    else if (FieldSyntax(f) == 2)
      v["def"] = "NULL";
    else
      v["def"] = "(char *) protobuf_c_empty_string";
    v["free"] = "protobuf_c_setters_free(a, m->" + v["f"] + ");";
    if (v["def"] != "NULL")
      v["free"] = "if (m->" + v["f"] + " != " + v["def"] + ")\n    " + v["free"];
  } else if (TypeOf(f) == FieldDescriptor::TYPE_BYTES) {
    v["def"] = "NULL";
    v["len"] = "0";
    v["free"] = "protobuf_c_setters_free(a, m->" + v["f"] + ".data);";
    if (f->has_default_value()) {
      v["def"] = FullNameToLower(f->full_name(), f->file()) + "__default_value_data";
      v["len"] = SimpleItoa(static_cast<int>(f->default_value_string().size()));
      v["free"] = "if (m->" + v["f"] + ".data != " + v["def"] + ")\n    " + v["free"];
    }
  }
  // the pb_c_file option const_strings
  v["cs"] = f->file()->options().GetExtension(pb_c_file).const_strings() ? "const " : "";
  if (TypeOf(f) == FieldDescriptor::TYPE_MESSAGE) {
    v["S"] = FullNameToC(f->message_type()->full_name(), f->message_type()->file());
    v["sub"] = FullNameToLower(f->message_type()->full_name(), f->message_type()->file());
  }
  const OneofDescriptor* o = f->containing_oneof();
  if (o != NULL) {
    v["o"] = CamelToLower(o->name());
    v["case"] = v["uc"] + "__" + CamelToUpper(o->name()) + "_" + CamelToUpper(f->name());
    v["notset"] = v["uc"] + "__" + CamelToUpper(o->name()) + "__NOT_SET";
  }
  return v;
}

// Free what the selected member of a oneof owns, and select nothing.
void GenerateOneofReset(const OneofDescriptor* o, google::protobuf::io::Printer* p) {
  Vars v = MessageVars(o->containing_type());
  v["o"] = CamelToLower(o->name());
  v["notset"] = v["uc"] + "__" + CamelToUpper(o->name()) + "__NOT_SET";
  p->Print(v,
      "static inline void\n"
      "$lc$__$o$__oneof_reset($M$ *m, ProtobufCAllocator *a)\n"
      "{\n"
      "  (void) a;\n"
      "  switch (m->$o$_case) {\n");
  for (int i = 0; i < o->field_count(); i++) {
    const FieldDescriptor* f = o->field(i);
    if (!IsPointerType(f))
      continue;
    Vars fv = FieldVars(f);
    p->Print(fv, "  case $case$:\n");
    if (TypeOf(f) == FieldDescriptor::TYPE_STRING)
      p->Print(fv, "    $free$\n");
    else if (TypeOf(f) == FieldDescriptor::TYPE_BYTES)
      p->Print(fv, "    $free$\n");
    else
      p->Print(fv, "    protobuf_c_setters_free_message(a, m->$f$);\n");
    p->Print("    break;\n");
  }
  p->Print(v,
      "  default:\n"
      "    break;\n"
      "  }\n"
      "  m->$o$_case = $notset$;\n"
      "}\n");
}

void GenerateOneofField(const FieldDescriptor* f, google::protobuf::io::Printer* p) {
  Vars v = FieldVars(f);
  p->Print(v,
      "static inline void\n"
      "$lc$__$f$__unset($M$ *m, ProtobufCAllocator *a)\n"
      "{\n"
      "  if (m->$o$_case == $case$)\n"
      "    $lc$__$o$__oneof_reset(m, a);\n"
      "}\n");
  switch (TypeOf(f)) {
    case FieldDescriptor::TYPE_STRING:
      p->Print(v,
          "static inline protobuf_c_boolean\n"
          "$lc$__$f$__set($M$ *m, const char *value, ProtobufCAllocator *a)\n"
          "{\n"
          "  char *copy;\n"
          "  if (value == NULL) {\n"
          "    $lc$__$f$__unset(m, a);\n"
          "    return 1;\n"
          "  }\n"
          "  copy = protobuf_c_setters_strdup(a, value);\n"
          "  if (copy == NULL)\n"
          "    return 0;\n"
          "  $lc$__$o$__oneof_reset(m, a);\n"
          "  m->$f$ = copy;\n"
          "  m->$o$_case = $case$;\n"
          "  return 1;\n"
          "}\n"
          "static inline void\n"
          "$lc$__$f$__set_take($M$ *m, char *value, ProtobufCAllocator *a)\n"
          "{\n"
          "  if (value == NULL) {\n"
          "    $lc$__$f$__unset(m, a);\n"
          "    return;\n"
          "  }\n"
          "  if (m->$o$_case == $case$ && m->$f$ == value)\n"
          "    return;\n"
          "  $lc$__$o$__oneof_reset(m, a);\n"
          "  m->$f$ = value;\n"
          "  m->$o$_case = $case$;\n"
          "}\n");
      break;
    case FieldDescriptor::TYPE_BYTES:
      p->Print(v,
          "static inline protobuf_c_boolean\n"
          "$lc$__$f$__set($M$ *m, const uint8_t *data, size_t len, ProtobufCAllocator *a)\n"
          "{\n"
          "  uint8_t *copy = (uint8_t *) protobuf_c_setters_dup(a, data, len);\n"
          "  if (copy == NULL)\n"
          "    return 0;\n"
          "  $lc$__$o$__oneof_reset(m, a);\n"
          "  m->$f$.len = len;\n"
          "  m->$f$.data = copy;\n"
          "  m->$o$_case = $case$;\n"
          "  return 1;\n"
          "}\n"
          "static inline void\n"
          "$lc$__$f$__set_take($M$ *m, uint8_t *data, size_t len, ProtobufCAllocator *a)\n"
          "{\n"
          "  if (data == NULL) {\n"
          "    $lc$__$f$__unset(m, a);\n"
          "    return;\n"
          "  }\n"
          "  if (!(m->$o$_case == $case$ && m->$f$.data == data))\n"
          "    $lc$__$o$__oneof_reset(m, a);\n"
          "  m->$f$.len = len;\n"
          "  m->$f$.data = data;\n"
          "  m->$o$_case = $case$;\n"
          "}\n");
      break;
    case FieldDescriptor::TYPE_MESSAGE:
      p->Print(v,
          "static inline void\n"
          "$lc$__$f$__set_take($M$ *m, $S$ *value, ProtobufCAllocator *a)\n"
          "{\n"
          "  if (value == NULL) {\n"
          "    $lc$__$f$__unset(m, a);\n"
          "    return;\n"
          "  }\n"
          "  if (m->$o$_case == $case$ && m->$f$ == value)\n"
          "    return;\n"
          "  $lc$__$o$__oneof_reset(m, a);\n"
          "  m->$f$ = value;\n"
          "  m->$o$_case = $case$;\n"
          "}\n"
          "static inline $S$ *\n"
          "$lc$__$f$__set_new($M$ *m, ProtobufCAllocator *a)\n"
          "{\n"
          "  $S$ *sub = ($S$ *) protobuf_c_setters_new(a, &$sub$__descriptor);\n"
          "  if (sub != NULL)\n"
          "    $lc$__$f$__set_take(m, sub, a);\n"
          "  return sub;\n"
          "}\n"
          "static inline protobuf_c_boolean\n"
          "$lc$__$f$__set_copy($M$ *m, const $S$ *value, ProtobufCAllocator *a)\n"
          "{\n"
          "  $S$ *copy = ($S$ *) protobuf_c_message_copy((const ProtobufCMessage *) value, a);\n"
          "  if (copy == NULL && value != NULL)\n"
          "    return 0;\n"
          "  $lc$__$f$__set_take(m, copy, a);\n"
          "  return 1;\n"
          "}\n");
      break;
    default:
      p->Print(v,
          "static inline void\n"
          "$lc$__$f$__set($M$ *m, $T$ value, ProtobufCAllocator *a)\n"
          "{\n"
          "  $lc$__$o$__oneof_reset(m, a);\n"
          "  m->$f$ = value;\n"
          "  m->$o$_case = $case$;\n"
          "}\n");
  }
}

void GenerateSingularField(const FieldDescriptor* f, google::protobuf::io::Printer* p) {
  Vars v = FieldVars(f);
  const bool optional = GetFieldLabel(f) == LABEL_OPTIONAL;
  v["set_has"] = HasHasFlag(f) ? "  m->has_" + v["f"] + " = 1;\n" : "";
  switch (TypeOf(f)) {
    case FieldDescriptor::TYPE_STRING:
      p->Print(v,
          "static inline protobuf_c_boolean\n"
          "$lc$__$f$__set($M$ *m, const char *value, ProtobufCAllocator *a)\n"
          "{\n"
          "  char *copy = $def$;\n"
          "  if (value != NULL && (copy = protobuf_c_setters_strdup(a, value)) == NULL)\n"
          "    return 0;\n"
          "  $free$\n"
          "  m->$f$ = copy;\n"
          "  return 1;\n"
          "}\n"
          "static inline void\n"
          "$lc$__$f$__set_take($M$ *m, char *value, ProtobufCAllocator *a)\n"
          "{\n"
          "  if (value == NULL)\n"
          "    value = $def$;\n"
          "  if (m->$f$ == value)\n"
          "    return;\n"
          "  $free$\n"
          "  m->$f$ = value;\n"
          "}\n");
      if (optional)
        p->Print(v,
            "static inline void\n"
            "$lc$__$f$__unset($M$ *m, ProtobufCAllocator *a)\n"
            "{\n"
            "  $lc$__$f$__set_take(m, NULL, a);\n"
            "}\n");
      break;
    case FieldDescriptor::TYPE_BYTES: {
      v["set_has_in"] = HasHasFlag(f) ? "    m->has_" + v["f"] + " = 1;\n" : "";
      v["set_no_has"] = HasHasFlag(f) ? "    m->has_" + v["f"] + " = 0;\n" : "";
      p->Print(v,
          "static inline protobuf_c_boolean\n"
          "$lc$__$f$__set($M$ *m, const uint8_t *data, size_t len, ProtobufCAllocator *a)\n"
          "{\n"
          "  uint8_t *copy = (uint8_t *) protobuf_c_setters_dup(a, data, len);\n"
          "  if (copy == NULL)\n"
          "    return 0;\n"
          "  $free$\n"
          "  m->$f$.len = len;\n"
          "  m->$f$.data = copy;\n"
          "$set_has$"
          "  return 1;\n"
          "}\n"
          "static inline void\n"
          "$lc$__$f$__set_take($M$ *m, uint8_t *data, size_t len, ProtobufCAllocator *a)\n"
          "{\n"
          "  if (data != NULL && m->$f$.data == data) {\n"
          "    m->$f$.len = len;\n"
          "$set_has_in$"
          "    return;\n"
          "  }\n"
          "  $free$\n"
          "  if (data != NULL) {\n"
          "    m->$f$.len = len;\n"
          "    m->$f$.data = data;\n"
          "$set_has_in$"
          "  } else {  /* back to the default */\n"
          "    m->$f$.len = $len$;\n"
          "    m->$f$.data = $def$;\n"
          "$set_no_has$"
          "  }\n"
          "}\n");
      if (optional)
        p->Print(v,
            "static inline void\n"
            "$lc$__$f$__unset($M$ *m, ProtobufCAllocator *a)\n"
            "{\n"
            "  $lc$__$f$__set_take(m, NULL, 0, a);\n"
            "}\n");
      break;
    }
    case FieldDescriptor::TYPE_MESSAGE:
      p->Print(v,
          "static inline void\n"
          "$lc$__$f$__set_take($M$ *m, $S$ *value, ProtobufCAllocator *a)\n"
          "{\n"
          "  if (m->$f$ == value)\n"
          "    return;\n"
          "  protobuf_c_setters_free_message(a, m->$f$);\n"
          "  m->$f$ = value;\n"
          "}\n"
          "static inline $S$ *\n"
          "$lc$__$f$__set_new($M$ *m, ProtobufCAllocator *a)\n"
          "{\n"
          "  $S$ *sub = ($S$ *) protobuf_c_setters_new(a, &$sub$__descriptor);\n"
          "  if (sub != NULL)\n"
          "    $lc$__$f$__set_take(m, sub, a);\n"
          "  return sub;\n"
          "}\n"
          "static inline protobuf_c_boolean\n"
          "$lc$__$f$__set_copy($M$ *m, const $S$ *value, ProtobufCAllocator *a)\n"
          "{\n"
          "  $S$ *copy = ($S$ *) protobuf_c_message_copy((const ProtobufCMessage *) value, a);\n"
          "  if (copy == NULL && value != NULL)\n"
          "    return 0;\n"
          "  $lc$__$f$__set_take(m, copy, a);\n"
          "  return 1;\n"
          "}\n");
      if (GetFieldLabel(f) != LABEL_REQUIRED)
        p->Print(v,
            "static inline void\n"
            "$lc$__$f$__unset($M$ *m, ProtobufCAllocator *a)\n"
            "{\n"
            "  $lc$__$f$__set_take(m, NULL, a);\n"
            "}\n");
      break;
    default:
      if (!HasHasFlag(f))
        break;  // assigning to the member is all there is to do
      // as in __INIT, where an enum without a default has its first value
      v["value_default"] = f->has_default_value() || f->type() == FieldDescriptor::TYPE_ENUM
          ? FieldGeneratorMap(f->containing_type()).get(f).GetDefaultValue() : "0";
      p->Print(v,
          "static inline void\n"
          "$lc$__$f$__set($M$ *m, $T$ value, ProtobufCAllocator *a)\n"
          "{\n"
          "  (void) a;\n"
          "  m->$f$ = value;\n"
          "  m->has_$f$ = 1;\n"
          "}\n"
          "static inline void\n"
          "$lc$__$f$__unset($M$ *m, ProtobufCAllocator *a)\n"
          "{\n"
          "  (void) a;\n"
          "  m->$f$ = $value_default$;\n"
          "  m->has_$f$ = 0;\n"
          "}\n");
  }
}

// free the elements and the array of a repeated field
void GenerateClearAll(const FieldDescriptor* f, google::protobuf::io::Printer* p) {
  Vars v = FieldVars(f);
  p->Print(v,
      "static inline void\n"
      "$lc$__$f$__clear_all($M$ *m, ProtobufCAllocator *a)\n"
      "{\n");
  if (IsPointerType(f)) {
    p->Print("  size_t i;\n");
    p->Print(v, "  for (i = 0; i < m->n_$f$; i++)\n");
    if (TypeOf(f) == FieldDescriptor::TYPE_STRING)
      p->Print(v, "    protobuf_c_setters_free(a, (void *) m->$f$[i]);\n");
    else if (TypeOf(f) == FieldDescriptor::TYPE_BYTES)
      p->Print(v, "    protobuf_c_setters_free(a, m->$f$[i].data);\n");
    else
      p->Print(v, "    protobuf_c_setters_free_message(a, m->$f$[i]);\n");
  }
  p->Print(v,
      "  protobuf_c_setters_free(a, m->$f$);\n"
      "  m->$f$ = NULL;\n"
      "  m->n_$f$ = 0;\n"
      "}\n");
}

// grow the array of `m->field` by `more`, into `array`
const char kGrow[] =
    "  array = ($array$) protobuf_c_setters_grow(a, m->$f$, m->n_$f$, $more$, sizeof(*m->$f$));\n"
    "  if (array == NULL)\n"
    "    return 0;\n"
    "  m->$f$ = array;\n";

void GenerateRepeatedField(const FieldDescriptor* f, google::protobuf::io::Printer* p) {
  Vars v = FieldVars(f);
  // the type of the array
  if (TypeOf(f) == FieldDescriptor::TYPE_STRING)
    v["array"] = v["cs"] + "char **";
  else if (TypeOf(f) == FieldDescriptor::TYPE_BYTES)
    v["array"] = "ProtobufCBinaryData *";
  else if (TypeOf(f) == FieldDescriptor::TYPE_MESSAGE)
    v["array"] = v["S"] + " **";
  else
    v["array"] = v["T"] + " *";
  GenerateClearAll(f, p);
  switch (TypeOf(f)) {
    case FieldDescriptor::TYPE_STRING:
      p->Print(v,
          "static inline protobuf_c_boolean\n"
          "$lc$__$f$__append_n($M$ *m, const char *const *values, size_t n, ProtobufCAllocator *a)\n"
          "{\n"
          "  $cs$char **array;\n"
          "  size_t i;\n"
          "  if (n == 0)\n"
          "    return 1;\n");
      v["more"] = "n";
      p->Print(v, kGrow);
      p->Print(v,
          "  for (i = 0; i < n; i++) {\n"
          "    array[m->n_$f$ + i] = protobuf_c_setters_strdup(a, values[i]);\n"
          "    if (array[m->n_$f$ + i] == NULL) {\n"
          "      while (i-- > 0)\n"
          "        protobuf_c_setters_free(a, (void *) array[m->n_$f$ + i]);\n"
          "      return 0;\n"
          "    }\n"
          "  }\n"
          "  m->n_$f$ += n;\n"
          "  return 1;\n"
          "}\n"
          "static inline protobuf_c_boolean\n"
          "$lc$__$f$__append($M$ *m, const char *value, ProtobufCAllocator *a)\n"
          "{\n"
          "  return $lc$__$f$__append_n(m, &value, 1, a);\n"
          "}\n"
          "static inline protobuf_c_boolean\n"
          "$lc$__$f$__append_take($M$ *m, char *value, ProtobufCAllocator *a)\n"
          "{\n"
          "  $cs$char **array;\n");
      v["more"] = "1";
      p->Print(v, kGrow);
      p->Print(v,
          "  array[m->n_$f$++] = value;\n"
          "  return 1;\n"
          "}\n");
      break;
    case FieldDescriptor::TYPE_BYTES:
      v["more"] = "1";
      p->Print(v,
          "static inline protobuf_c_boolean\n"
          "$lc$__$f$__append_take($M$ *m, uint8_t *data, size_t len, ProtobufCAllocator *a)\n"
          "{\n"
          "  ProtobufCBinaryData *array;\n");
      p->Print(v, kGrow);
      p->Print(v,
          "  array[m->n_$f$].len = len;\n"
          "  array[m->n_$f$++].data = data;\n"
          "  return 1;\n"
          "}\n"
          "static inline protobuf_c_boolean\n"
          "$lc$__$f$__append($M$ *m, const uint8_t *data, size_t len, ProtobufCAllocator *a)\n"
          "{\n"
          "  uint8_t *copy = (uint8_t *) protobuf_c_setters_dup(a, data, len);\n"
          "  if (copy == NULL)\n"
          "    return 0;\n"
          "  if (!$lc$__$f$__append_take(m, copy, len, a)) {\n"
          "    protobuf_c_setters_free(a, copy);\n"
          "    return 0;\n"
          "  }\n"
          "  return 1;\n"
          "}\n");
      break;
    case FieldDescriptor::TYPE_MESSAGE:
      v["more"] = "1";
      p->Print(v,
          "static inline protobuf_c_boolean\n"
          "$lc$__$f$__append_take($M$ *m, $S$ *value, ProtobufCAllocator *a)\n"
          "{\n"
          "  $S$ **array;\n");
      p->Print(v, kGrow);
      p->Print(v,
          "  array[m->n_$f$++] = value;\n"
          "  return 1;\n"
          "}\n"
          "/* the first of the `n` new elements; NULL if there is no memory (or the field is still empty) */\n"
          "static inline $S$ **\n"
          "$lc$__$f$__append_new_n($M$ *m, size_t n, ProtobufCAllocator *a)\n"
          "{\n"
          "  if (!protobuf_c_setters_append_new_n(a, &m->$f$, &m->n_$f$, n, &$sub$__descriptor))\n"
          "    return NULL;\n"
          "  return m->$f$ != NULL ? m->$f$ + (m->n_$f$ - n) : NULL;\n"
          "}\n"
          "static inline $S$ *\n"
          "$lc$__$f$__append_new($M$ *m, ProtobufCAllocator *a)\n"
          "{\n"
          "  $S$ **added = $lc$__$f$__append_new_n(m, 1, a);\n"
          "  return added != NULL ? *added : NULL;\n"
          "}\n"
          "static inline protobuf_c_boolean\n"
          "$lc$__$f$__append_copy($M$ *m, const $S$ *value, ProtobufCAllocator *a)\n"
          "{\n"
          "  $S$ *copy = ($S$ *) protobuf_c_message_copy((const ProtobufCMessage *) value, a);\n"
          "  if (copy == NULL)\n"
          "    return 0;\n"
          "  if (!$lc$__$f$__append_take(m, copy, a)) {\n"
          "    protobuf_c_setters_free_message(a, copy);\n"
          "    return 0;\n"
          "  }\n"
          "  return 1;\n"
          "}\n");
      break;
    default:
      v["more"] = "n";
      p->Print(v,
          "static inline protobuf_c_boolean\n"
          "$lc$__$f$__append_n($M$ *m, const $T$ *values, size_t n, ProtobufCAllocator *a)\n"
          "{\n"
          "  $T$ *array;\n"
          "  if (n == 0)\n"
          "    return 1;\n");
      p->Print(v, kGrow);
      p->Print(v,
          "  memcpy(array + m->n_$f$, values, n * sizeof(*array));\n"
          "  m->n_$f$ += n;\n"
          "  return 1;\n"
          "}\n"
          "static inline protobuf_c_boolean\n"
          "$lc$__$f$__append($M$ *m, $T$ value, ProtobufCAllocator *a)\n"
          "{\n"
          "  return $lc$__$f$__append_n(m, &value, 1, a);\n"
          "}\n");
  }
}

void GenerateMessageFunctions(const Descriptor* m, google::protobuf::io::Printer* p) {
  Vars v = MessageVars(m);
  p->Print(v,
      "static inline $M$ *\n"
      "$lc$__new(ProtobufCAllocator *a)\n"
      "{\n"
      "  $M$ *m = ($M$ *) protobuf_c_setters_alloc(a, sizeof($M$));\n"
      "  if (m != NULL)\n"
      "    $lc$__init(m);\n"
      "  return m;\n"
      "}\n"
      "static inline $M$ *\n"
      "$lc$__copy(const $M$ *src, ProtobufCAllocator *a)\n"
      "{\n"
      "  return ($M$ *) protobuf_c_message_copy((const ProtobufCMessage *) src, a);\n"
      "}\n"
      "static inline protobuf_c_boolean\n"
      "$lc$__assign($M$ *dst, const $M$ *src, ProtobufCAllocator *a)\n"
      "{\n"
      "  $M$ tmp;\n"
      "  if (dst == src)\n"
      "    return 1;\n"
      // the copy is made before dst is touched: src may be inside it
      "  if (!protobuf_c_message_copy_onto((ProtobufCMessage *) &tmp, (const ProtobufCMessage *) src, a))\n"
      "    return 0;\n"
      "  protobuf_c_message_clear_unpacked((ProtobufCMessage *) dst, a);\n"
      // memcpy, not `=`: C++ would make an assignment operator, which touches deprecated fields
      "  memcpy(dst, &tmp, sizeof(tmp));\n"
      "  return 1;\n"
      "}\n"
      "static inline protobuf_c_boolean\n"
      "$lc$__copy_onto($M$ *dst, const $M$ *src, ProtobufCAllocator *a)\n"
      "{\n"
      "  return protobuf_c_message_copy_onto((ProtobufCMessage *) dst, (const ProtobufCMessage *) src, a);\n"
      "}\n"
      "static inline protobuf_c_boolean\n"
      "$lc$__merge($M$ *dst, const $M$ *src, ProtobufCAllocator *a)\n"
      "{\n"
      "  return protobuf_c_message_merge((ProtobufCMessage *) dst, (const ProtobufCMessage *) src, a);\n"
      "}\n"
      "static inline void\n"
      "$lc$__clear($M$ *m, ProtobufCAllocator *a)\n"
      "{\n"
      "  protobuf_c_message_clear_unpacked((ProtobufCMessage *) m, a);\n"
      "}\n");
}

// the functions of one message, not of those nested in it
void GenerateOneMessage(const Descriptor* m, google::protobuf::io::Printer* p) {
  p->Print("\n/* $name$ */\n", "name", std::string(m->full_name()));
  for (int i = 0; i < m->oneof_decl_count(); i++)
    GenerateOneofReset(m->oneof_decl(i), p);
  for (int i = 0; i < m->field_count(); i++) {
    const FieldDescriptor* f = m->field(i);
    if (f->containing_oneof() != NULL)
      GenerateOneofField(f, p);
    else if (f->is_repeated())
      GenerateRepeatedField(f, p);
    else
      GenerateSingularField(f, p);
  }
  GenerateMessageFunctions(m, p);
}

void GenerateMessage(const Descriptor* m, google::protobuf::io::Printer* p) {
  for (int i = 0; i < m->nested_type_count(); i++)
    GenerateMessage(m->nested_type(i), p);
  GenerateOneMessage(m, p);
}

std::string Padded(const std::string& s, size_t width) {
  return s + std::string(s.size() < width ? width - s.size() : 1, ' ');
}

// "const char *value" -> "const char          *value", as the other declarations have it
std::string AlignedParameter(const std::string& param) {
  size_t star = param.rfind('*');
  if (star == std::string::npos) {
    size_t space = param.rfind(' ');
    return Padded(param.substr(0, space), 21) + param.substr(space + 1);
  }
  size_t first = star;
  while (first > 0 && param[first - 1] == '*')
    first--;
  size_t type_end = param.find_last_not_of(' ', first - 1) + 1;
  std::string stars = param.substr(first, star + 1 - first);
  return Padded(param.substr(0, type_end), 21 - stars.size()) + stars + param.substr(star + 1);
}

// The declaration of each "static inline T\nname(parameters)" of `definitions`.
std::string Declarations(const std::string& definitions) {
  const std::string start = "static inline ";
  std::string out;
  for (size_t at = definitions.find(start); at != std::string::npos; at = definitions.find(start, at + 1)) {
    size_t type_end = definitions.find('\n', at);
    size_t line_end = definitions.find('\n', type_end + 1);
    std::string line = definitions.substr(type_end + 1, line_end - type_end - 1);
    size_t open = line.find('(');
    std::string name = line.substr(0, open);
    // internal to the setters
    if (name.size() >= 13 && name.compare(name.size() - 13, 13, "__oneof_reset") == 0)
      continue;
    std::string params = line.substr(open + 1, line.rfind(')') - open - 1);

    out += definitions.substr(at, type_end - at) + "\n";
    out += "       " + name + "\n";
    size_t from = 0;
    for (bool first = true;; first = false) {
      size_t comma = params.find(", ", from);
      out += std::string(21, ' ') + (first ? "(" : " ");
      out += AlignedParameter(params.substr(from, comma == std::string::npos ? comma : comma - from));
      if (comma == std::string::npos)
        break;
      out += ",\n";
      from = comma + 2;
    }
    out += ");\n";
  }
  return out;
}

}  // namespace

void GenerateSetterDeclarations(const Descriptor* m, google::protobuf::io::Printer* printer) {
  for (int i = 0; i < m->nested_type_count(); i++)
    GenerateSetterDeclarations(m->nested_type(i), printer);

  std::string definitions;
  {
    google::protobuf::io::StringOutputStream stream(&definitions);
    google::protobuf::io::Printer p(&stream, '$');
    GenerateOneMessage(m, &p);
  }
  printer->Print("/* $name$ setters */\n", "name", FullNameToC(m->full_name(), m->file()));
  printer->PrintRaw(Declarations(definitions));
}

void GenerateSetters(const google::protobuf::FileDescriptor* file,
                     google::protobuf::io::Printer* printer) {
  printer->Print("\n/* --- setters (see SETTERS.md) --- */\n");
  // a deprecated field is still freed by clear(), and set by its own functions
  printer->PrintRaw("#if defined(__GNUC__)\n#pragma GCC diagnostic push\n"
                    "#pragma GCC diagnostic ignored \"-Wdeprecated-declarations\"\n#endif\n");
  for (int i = 0; i < file->message_type_count(); i++)
    GenerateMessage(file->message_type(i), printer);
  printer->PrintRaw("#if defined(__GNUC__)\n#pragma GCC diagnostic pop\n#endif\n\n");
}

}  // namespace protobuf_c
