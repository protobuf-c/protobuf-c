// Protocol Buffers - Google's data interchange format
// Copyright 2008 Google Inc.  All rights reserved.
// http://code.google.com/p/protobuf/
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are
// met:
//
//     * Redistributions of source code must retain the above copyright
// notice, this list of conditions and the following disclaimer.
//     * Redistributions in binary form must reproduce the above
// copyright notice, this list of conditions and the following disclaimer
// in the documentation and/or other materials provided with the
// distribution.
//     * Neither the name of Google Inc. nor the names of its
// contributors may be used to endorse or promote products derived from
// this software without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
// "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
// LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
// A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
// OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
// SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
// LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
// DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
// THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
// (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
// OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

// Author: kenton@google.com (Kenton Varda)
//  Based on original Protocol Buffers design by
//  Sanjay Ghemawat, Jeff Dean, and others.

// Copyright (c) 2008-2025, Dave Benson and the protobuf-c authors.
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are
// met:
//
//     * Redistributions of source code must retain the above copyright
// notice, this list of conditions and the following disclaimer.
//
//     * Redistributions in binary form must reproduce the above
// copyright notice, this list of conditions and the following disclaimer
// in the documentation and/or other materials provided with the
// distribution.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
// "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
// LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
// A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
// OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
// SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
// LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
// DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
// THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
// (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
// OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

// Modified to implement C code by Dave Benson.

#include <cstdint>
#include <map>
#include <memory>
#include <sstream>
#include <set>
#include <vector>

#include <float.h>
#include <stdio.h>		// for snprintf

#include <google/protobuf/descriptor.h>
#include <google/protobuf/descriptor.pb.h>
#include <google/protobuf/compiler/code_generator.h>
#include <google/protobuf/stubs/common.h>

#include "c_helpers.h"
#include "compat.h"

namespace protobuf_c {

#if defined(_MSC_VER)
// FIXME: In the case where the generated string is longer than the buffer,
// _snprint() returns a negative value, where snprintf() returns the number
// of characters that *would* have been stored, had there been room.
// That is fundamental, as it allows snprintf() to be used to find the size
// necessary for the buffer, simply by calling it with the size of the buffer
// passed in as zero.
// Note: at the present moment return value isn't used in the code.
#define snprintf _snprintf
#pragma warning(disable:4800)
#pragma warning(disable:4996)
#endif

std::string SimpleFtoa(float f) {
  char buf[100];
  snprintf(buf,sizeof(buf),"%.*g", FLT_DIG, f);
  buf[sizeof(buf)-1] = 0;		/* should NOT be necessary */
  return buf;
}

std::string SimpleDtoa(double d) {
  char buf[100];
  snprintf(buf,sizeof(buf),"%.*g", DBL_DIG, d);
  buf[sizeof(buf)-1] = 0;		/* should NOT be necessary */
  return buf;
}

std::string CamelToUpper(compat::StringView name) {
  bool was_upper = true;		// suppress initial _
  std::string rv = "";
  int len = name.length();
  for (int i = 0; i < len; i++) {
    bool is_upper = isupper(name[i]);
    if (is_upper) {
      if (!was_upper)
	rv += '_';
      rv += name[i];
    } else {
      rv += toupper(name[i]);
    }
    was_upper = is_upper;
  }
  return rv;
}

std::string CamelToLower(compat::StringView name) {
  bool was_upper = true;		// suppress initial _
  std::string rv = "";
  int len = name.length();
  for (int i = 0; i < len; i++) {
    bool is_upper = isupper(name[i]);
    if (is_upper) {
      if (!was_upper)
	rv += '_';
      rv += tolower(name[i]);
    } else {
      rv += name[i];
    }
    was_upper = is_upper;
  }
  return rv;
}

std::string ToUpper(compat::StringView name) {
  std::string rv = "";
  int len = name.length();
  for (int i = 0; i < len; i++) {
    rv += toupper(name[i]);
  }
  return rv;
}

std::string ToLower(compat::StringView name) {
  std::string rv = "";
  int len = name.length();
  for (int i = 0; i < len; i++) {
    rv += tolower(name[i]);
  }
  return rv;
}

std::string ToCamel(compat::StringView name) {
  std::string rv = "";
  int len = name.length();
  bool next_is_upper = true;
  for (int i = 0; i < len; i++) {
    if (name[i] == '_') {
      next_is_upper = true;
    } else if (next_is_upper) {
      rv += toupper (name[i]);
      next_is_upper = false;
    } else {
      rv += name[i];
    }
  }
  return rv;
}

std::string OverrideFullName(compat::StringView full_name, const google::protobuf::FileDescriptor* file) {
  const ProtobufCFileOptions opt = file->options().GetExtension(pb_c_file);
  if (!opt.has_c_package())
    return std::string(full_name);

  std::string new_name = opt.c_package();
  if (file->package().empty())
    new_name += ".";

  return new_name + std::string(full_name.substr(file->package().length()));
}

std::string FullNameToLower(compat::StringView full_name, const google::protobuf::FileDescriptor* file) {
  std::vector<std::string> pieces;
  SplitStringUsing(OverrideFullName(full_name, file), ".", &pieces);
  std::string rv = "";
  for (unsigned i = 0; i < pieces.size(); i++) {
    if (pieces[i] == "") continue;
    if (rv != "") rv += "__";
    rv += CamelToLower(pieces[i]);
  }
  return rv;
}

std::string FullNameToUpper(compat::StringView full_name, const google::protobuf::FileDescriptor* file) {
  std::vector<std::string> pieces;
  SplitStringUsing(OverrideFullName(full_name, file), ".", &pieces);
  std::string rv = "";
  for (unsigned i = 0; i < pieces.size(); i++) {
    if (pieces[i] == "") continue;
    if (rv != "") rv += "__";
    rv += CamelToUpper(pieces[i]);
  }
  return rv;
}

std::string FullNameToC(compat::StringView full_name, const google::protobuf::FileDescriptor* file) {
  std::vector<std::string> pieces;
  SplitStringUsing(OverrideFullName(full_name, file), ".", &pieces);
  std::string rv = "";
  for (unsigned i = 0; i < pieces.size(); i++) {
    if (pieces[i] == "") continue;
    if (rv != "") rv += "__";
    rv += ToCamel(pieces[i]);
  }
  return rv;
}

void PrintComment(google::protobuf::io::Printer* printer, std::string comment)
{
   if (!comment.empty())
   {
      std::vector<std::string> comment_lines;
      SplitStringUsing (comment, "\r\n", &comment_lines);
      printer->Print ("/*\n");
      for (size_t i = 0; i < comment_lines.size(); i++)
      {
         if (!comment_lines[i].empty())
         {
            /* Make sure we don't inadvertently close the comment block */
            if (comment_lines[i][0] == '/')
               comment_lines[i] = ' ' + comment_lines[i];

            /* Or cause other compiler issues. */
            size_t delim_i;
            while ((delim_i = comment_lines[i].find("/*")) != std::string::npos)
               comment_lines[i][delim_i] = ' ';

            while ((delim_i = comment_lines[i].find("*/")) != std::string::npos)
               comment_lines[i][delim_i + 1] = ' ';

            printer->Print (" *$line$\n", "line", comment_lines[i]);
         }
      }
      printer->Print (" */\n");
   }
}

std::string ConvertToSpaces(compat::StringView input) {
  return std::string(input.size(), ' ');
}

int compare_name_indices_by_name(const void *a, const void *b)
{
  const NameIndex *ni_a = (const NameIndex *) a;
  const NameIndex *ni_b = (const NameIndex *) b;
  return ni_a->name.compare(ni_b->name);
}

std::string CEscape(compat::StringView src);

const char* const kKeywordList[] = {
  "and", "and_eq", "asm", "auto", "bitand", "bitor", "bool", "break", "case",
  "catch", "char", "class", "compl", "const", "const_cast", "continue",
  "default", "delete", "do", "double", "dynamic_cast", "else", "enum",
  "explicit", "extern", "false", "float", "for", "friend", "goto", "if",
  "inline", "int", "long", "mutable", "namespace", "new", "not", "not_eq",
  "operator", "or", "or_eq", "private", "protected", "public", "register",
  "reinterpret_cast", "return", "short", "signed", "sizeof", "static",
  "static_cast", "struct", "switch", "template", "this", "throw", "true", "try",
  "typedef", "typeid", "typename", "union", "unsigned", "using", "virtual",
  "void", "volatile", "wchar_t", "while", "xor", "xor_eq"
};

std::set<std::string> MakeKeywordsMap() {
  std::set<std::string> result;
  for (size_t i = 0; i < GOOGLE_ARRAYSIZE(kKeywordList); i++) {
    result.insert(kKeywordList[i]);
  }
  return result;
}

std::set<std::string> kKeywords = MakeKeywordsMap();

std::string FieldName(const google::protobuf::FieldDescriptor* field) {
  std::string result = ToLower(field->name());
  if (kKeywords.count(result) > 0) {
    result.append("_");
  }
  return result;
}

std::string FieldDeprecated(const google::protobuf::FieldDescriptor* field) {
  if (field->options().deprecated()) {
    return " PROTOBUF_C__DEPRECATED";
  }
  return "";
}

std::string StripProto(compat::StringView filename) {
  if (HasSuffixString(filename, ".protodevel")) {
    return StripSuffixString(filename, ".protodevel");
  } else {
    return StripSuffixString(filename, ".proto");
  }
}

// Convert a file name into a valid identifier.
std::string FilenameIdentifier(compat::StringView filename) {
  std::string result;
  for (unsigned i = 0; i < filename.size(); i++) {
    if (isalnum(filename[i])) {
      result.push_back(filename[i]);
    } else {
      // Not alphanumeric.  To avoid any possibility of name conflicts we
      // use the hex code for the character.
      result.push_back('_');
      char buffer[32];
      result.append(FastHexToBuffer(static_cast<std::uint8_t>(filename[i]), buffer));
    }
  }
  return result;
}

std::string GetLabelName(FieldLabel label) {
  switch (label) {
    case LABEL_OPTIONAL: return "optional";
    case LABEL_REQUIRED: return "required";
    case LABEL_REPEATED: return "repeated";
  }
  return "bad-label";
}

unsigned
WriteIntRanges(google::protobuf::io::Printer* printer, int n_values, const int *values, compat::StringView name)
{
  std::map<std::string, std::string> vars;
  vars["name"] = std::string(name);
  if (n_values > 0) {
    int n_ranges = 1;
    for (int i = 1; i < n_values; i++) {
      if (values[i-1] + 1 != values[i])
        n_ranges++;
    }
    vars["n_ranges"] = SimpleItoa(n_ranges);
    printer->Print(vars, "static const ProtobufCIntRange $name$[$n_ranges$ + 1] =\n"
                         "{\n");
    int last_range_start = 0;
    for (int i = 1; i < n_values; i++) {
      if (values[i-1] + 1 != values[i]) {
        int count = i - last_range_start;
	int expected = values[i-1] + 1;
        vars["start_value"] = SimpleItoa(expected - count);
        vars["orig_offset"] = SimpleItoa(last_range_start);
        printer->Print (vars, "  { $start_value$, $orig_offset$ },\n");
	last_range_start = i;
      }
    }
    // write last real entry
    {
      int i = n_values;
      int count = i - last_range_start;
      int expected = values[i-1] + 1;
      vars["start_value"] = SimpleItoa(expected - count);
      vars["orig_offset"] = SimpleItoa(last_range_start);
      printer->Print (vars, "  { $start_value$, $orig_offset$ },\n");
    }
    // write sentinel entry
    vars["n_entries"] = SimpleItoa(n_values);
    printer->Print (vars, "  { 0, $n_entries$ }\n");
    printer->Print (vars, "};\n");
    return n_ranges;
  } else {
    printer->Print (vars, "#define $name$ NULL\n");
    return 0;
  }
}
    
// ----------------------------------------------------------------------
// SplitStringUsing()
//    Split a string using a character delimiter. Append the components
//    to 'result'.
//
// Note: For multi-character delimiters, this routine will split on *ANY* of
// the characters in the string, not the entire string as a single delimiter.
// ----------------------------------------------------------------------
template <typename ITR>
static inline
void SplitStringToIteratorUsing(compat::StringView full,
                                const char* delim,
                                ITR& result) {
  // Optimize the common case where delim is a single character.
  if (delim[0] != '\0' && delim[1] == '\0') {
    char c = delim[0];
    const char* p = full.data();
    const char* end = p + full.size();
    while (p != end) {
      if (*p == c) {
        ++p;
      } else {
        const char* start = p;
        while (++p != end && *p != c);
        *result++ = std::string(start, p - start);
      }
    }
    return;
  }

  std::string::size_type begin_index, end_index;
  begin_index = full.find_first_not_of(delim);
  while (begin_index != std::string::npos) {
    end_index = full.find_first_of(delim, begin_index);
    if (end_index == std::string::npos) {
      *result++ = std::string(full.substr(begin_index));
      return;
    }
    *result++ = std::string(full.substr(begin_index, (end_index - begin_index)));
    begin_index = full.find_first_not_of(delim, end_index);
  }
}

void SplitStringUsing(compat::StringView full,
                      const char* delim,
                      std::vector<std::string>* result) {
  std::back_insert_iterator< std::vector<std::string> > it(*result);
  SplitStringToIteratorUsing(full, delim, it);
}

char* FastHexToBuffer(int i, char* buffer)
{
  snprintf(buffer, 16, "%x", i);
  return buffer;
}

static int CEscapeInternal(const char* src, int src_len, char* dest,
                           int dest_len, bool use_hex) {
  const char* src_end = src + src_len;
  int used = 0;
  bool last_hex_escape = false; // true if last output char was \xNN

  for (; src < src_end; src++) {
    if (dest_len - used < 2)   // Need space for two letter escape
      return -1;

    bool is_hex_escape = false;
    switch (*src) {
      case '\n': dest[used++] = '\\'; dest[used++] = 'n';  break;
      case '\r': dest[used++] = '\\'; dest[used++] = 'r';  break;
      case '\t': dest[used++] = '\\'; dest[used++] = 't';  break;
      case '\"': dest[used++] = '\\'; dest[used++] = '\"'; break;
      case '\'': dest[used++] = '\\'; dest[used++] = '\''; break;
      case '\\': dest[used++] = '\\'; dest[used++] = '\\'; break;
      default:
        // Note that if we emit \xNN and the src character after that is a hex
        // digit then that digit must be escaped too to prevent it being
        // interpreted as part of the character code by C.
        if (!isprint(*src) || (last_hex_escape && isxdigit(*src))) {
          if (dest_len - used < 4) // need space for 4 letter escape
            return -1;
          snprintf(dest + used, dest_len - used, (use_hex ? "\\x%02x" : "\\%03o"),
                  static_cast<std::uint8_t>(*src));
          is_hex_escape = use_hex;
          used += 4;
        } else {
          dest[used++] = *src; break;
        }
    }
    last_hex_escape = is_hex_escape;
  }

  if (dest_len - used < 1)   // make sure that there is room for \0
    return -1;

  dest[used] = '\0';   // doesn't count towards return value though
  return used;
}

std::string CEscape(compat::StringView src) {
  const int dest_length = src.size() * 4 + 1; // Maximum possible expansion
  std::unique_ptr<char[]> dest(new char[dest_length]);
  const int len = CEscapeInternal(src.data(), src.size(),
                                  dest.get(), dest_length, false);
  GOOGLE_DCHECK_GE(len, 0);
  return std::string(dest.get(), len);
}

#if GOOGLE_PROTOBUF_VERSION >= 5026000

namespace {

using google::protobuf::FeatureSet;

// The resolved features are offered to code generators as a protected static
// member of CodeGenerator (since protobuf 26): this subclass, which is never
// instantiated, makes it callable from here.
class ResolvedFeatures : public google::protobuf::compiler::CodeGenerator {
 public:
  template <typename DescriptorT>
  static const FeatureSet& Get(const DescriptorT& desc) {
    return GetResolvedSourceFeatures(desc);
  }
};

template <typename DescriptorT>
FeatureValues GetFeatureValues(const DescriptorT* desc) {
  const FeatureSet& f = ResolvedFeatures::Get(*desc);
  FeatureValues v;
  v.field_presence = f.field_presence();
  v.enum_type = f.enum_type();
  v.repeated_field_encoding = f.repeated_field_encoding();
  v.utf8_validation = f.utf8_validation();
  v.message_encoding = f.message_encoding();
  v.json_format = f.json_format();
  return v;
}

#else  // GOOGLE_PROTOBUF_VERSION < 5026000

namespace {

// What a field says for itself, over what its file's syntax says.
inline void AdjustFeatures(const google::protobuf::FieldDescriptor* field,
                           FeatureValues* v) {
  if (field->is_required())
    v->field_presence = 3;  // LEGACY_REQUIRED
  if (field->options().has_packed())
    v->repeated_field_encoding = field->options().packed() ? 1 : 2;
}
inline void AdjustFeatures(const google::protobuf::Descriptor*, FeatureValues*) {}
inline void AdjustFeatures(const google::protobuf::EnumDescriptor*,
                           FeatureValues*) {}

// Older protobuf does not resolve features, but it has no editions to offer
// us either: proto2 and proto3 each stand for a fixed set of values (those of
// FeatureSet in descriptor.proto).
template <typename DescriptorT>
FeatureValues GetFeatureValues(const DescriptorT* desc) {
  // (copying a whole file to learn its syntax is done once per file)
  static std::map<const google::protobuf::FileDescriptor*, bool> is_proto3;
  auto found = is_proto3.find(desc->file());
  if (found == is_proto3.end()) {
    google::protobuf::FileDescriptorProto proto;
    desc->file()->CopyTo(&proto);
    found = is_proto3.emplace(desc->file(), proto.syntax() == "proto3").first;
  }
  const FeatureValues proto2 = {
    1,  // field_presence: EXPLICIT
    2,  // enum_type: CLOSED
    2,  // repeated_field_encoding: EXPANDED
    3,  // utf8_validation: NONE
    1,  // message_encoding: LENGTH_PREFIXED
    2,  // json_format: LEGACY_BEST_EFFORT
  };
  const FeatureValues proto3 = {
    2,  // field_presence: IMPLICIT
    1,  // enum_type: OPEN
    1,  // repeated_field_encoding: PACKED
    2,  // utf8_validation: VERIFY
    1,  // message_encoding: LENGTH_PREFIXED
    1,  // json_format: ALLOW
  };
  FeatureValues v = found->second ? proto3 : proto2;
  AdjustFeatures(desc, &v);
  return v;
}

#endif

std::string FeaturesName(const google::protobuf::FileDescriptor* file,
                         const FeatureValues& v) {
  std::ostringstream s;
  s << FilenameIdentifier(file->name()) << "__features_"
    << v.field_presence << '_' << v.enum_type << '_'
    << v.repeated_field_encoding << '_' << v.utf8_validation << '_'
    << v.message_encoding << '_' << v.json_format;
  return s.str();
}

// The shared instances of the runtime (protobuf_c_features_v2, ...) stand for
// the sets that proto2, proto3 and edition 2023 files mostly have: no
// definition is written for them.
const char* SharedFeaturesName(const FeatureValues& v) {
  static const struct {
    const char* name;
    FeatureValues v;
  } shared[] = {
    // field_presence, enum_type, repeated_field_encoding, utf8_validation,
    // message_encoding, json_format
    {"protobuf_c_features_v2", {1, 2, 2, 3, 1, 2}},
    {"protobuf_c_features_v3", {2, 1, 1, 2, 1, 1}},
    {"protobuf_c_features_edition_2023", {1, 1, 1, 2, 1, 1}},
  };
  for (const auto& s : shared) {
    if (s.v.field_presence == v.field_presence && s.v.enum_type == v.enum_type &&
        s.v.repeated_field_encoding == v.repeated_field_encoding &&
        s.v.utf8_validation == v.utf8_validation &&
        s.v.message_encoding == v.message_encoding &&
        s.v.json_format == v.json_format)
      return s.name;
  }
  return NULL;
}

template <typename DescriptorT>
std::string FeaturesRef(const DescriptorT* desc) {
  const FeatureValues v = GetFeatureValues(desc);
  const char* shared = SharedFeaturesName(v);
  if (shared != NULL)
    return std::string("&") + shared;
  return "&" + FeaturesName(desc->file(), v);
}

typedef std::set<std::string> NameSet;

void CollectEnum(const google::protobuf::EnumDescriptor* e,
                 std::map<std::string, FeatureValues>* out) {
  FeatureValues v = GetFeatureValues(e);
  if (SharedFeaturesName(v) == NULL)
    (*out)[FeaturesName(e->file(), v)] = v;
}

void CollectField(const google::protobuf::FieldDescriptor* f,
                  std::map<std::string, FeatureValues>* out) {
  FeatureValues v = GetFeatureValues(f);
  if (SharedFeaturesName(v) == NULL)
    (*out)[FeaturesName(f->file(), v)] = v;
}

void CollectMessage(const google::protobuf::Descriptor* m,
                    std::map<std::string, FeatureValues>* out) {
  FeatureValues v = GetFeatureValues(m);
  if (SharedFeaturesName(v) == NULL)
    (*out)[FeaturesName(m->file(), v)] = v;
  for (int i = 0; i < m->field_count(); i++)
    CollectField(m->field(i), out);
  for (int i = 0; i < m->enum_type_count(); i++)
    CollectEnum(m->enum_type(i), out);
  for (int i = 0; i < m->nested_type_count(); i++)
    CollectMessage(m->nested_type(i), out);
}

}  // namespace

std::string FeaturesReference(const google::protobuf::Descriptor* desc) {
  return FeaturesRef(desc);
}
std::string FeaturesReference(const google::protobuf::FieldDescriptor* desc) {
  return FeaturesRef(desc);
}
std::string FeaturesReference(const google::protobuf::EnumDescriptor* desc) {
  return FeaturesRef(desc);
}

// The presence and the encoding of a field are told by its label and its
// PACKED flag, so they do not count as a difference.
bool FieldFeaturesDifferFromMessage(const google::protobuf::FieldDescriptor* field) {
  FeatureValues f = GetFeatureValues(field);
  const FeatureValues m = GetFeatureValues(field->containing_type());

  f.field_presence = m.field_presence;
  f.repeated_field_encoding = m.repeated_field_encoding;
  return f.enum_type != m.enum_type || f.utf8_validation != m.utf8_validation ||
         f.message_encoding != m.message_encoding || f.json_format != m.json_format;
}

void PrintFeaturesDefinitions(const google::protobuf::FileDescriptor* file,
                              google::protobuf::io::Printer* printer) {
  std::map<std::string, FeatureValues> all;
  for (int i = 0; i < file->message_type_count(); i++)
    CollectMessage(file->message_type(i), &all);
  for (int i = 0; i < file->enum_type_count(); i++)
    CollectEnum(file->enum_type(i), &all);
  // Extensions get no descriptor in the generated code, so their features are
  // not recorded.
  if (all.empty())
    return;

  printer->Print("/* Resolved edition features that are not those of proto2, proto3 or\n"
                 " * edition 2023 (protobuf_c_features_v2, ...), shared by the descriptors below. */\n");
  for (const auto& kv : all) {
    std::map<std::string, std::string> vars;
    vars["name"] = kv.first;
    vars["field_presence"] = SimpleItoa(kv.second.field_presence);
    vars["enum_type"] = SimpleItoa(kv.second.enum_type);
    vars["repeated_field_encoding"] = SimpleItoa(kv.second.repeated_field_encoding);
    vars["utf8_validation"] = SimpleItoa(kv.second.utf8_validation);
    vars["message_encoding"] = SimpleItoa(kv.second.message_encoding);
    vars["json_format"] = SimpleItoa(kv.second.json_format);
    printer->Print(vars,
      "static const ProtobufCFeatures $name$ =\n"
      "{\n"
      "  $field_presence$, /* field_presence */\n"
      "  $enum_type$, /* enum_type */\n"
      "  $repeated_field_encoding$, /* repeated_field_encoding */\n"
      "  $utf8_validation$, /* utf8_validation */\n"
      "  $message_encoding$, /* message_encoding */\n"
      "  $json_format$, /* json_format */\n"
      "  { 0 }\n"
      "};\n");
  }
  printer->Print("\n");
}

}  // namespace protobuf_c
