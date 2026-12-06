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

#include <cctype>
#include <map>
#include <memory>
#include <utility>
#include <vector>

#include <google/protobuf/io/printer.h>
#include <google/protobuf/io/zero_copy_stream.h>

#include <protobuf-c/protobuf-c.pb.h>
#include "c_file.h"
#include "c_generator.h"
#include "c_helpers.h"

namespace protobuf_c {

// Parses a set of comma-delimited name/value pairs, e.g.:
//   "foo=bar,baz,qux=corge"
// parses to the pairs:
//   ("foo", "bar"), ("baz", ""), ("qux", "corge")
void ParseOptions(const std::string& text, std::vector<std::pair<std::string, std::string> >* output) {
  std::vector<std::string> parts;
  SplitStringUsing(text, ",", &parts);

  for (unsigned i = 0; i < parts.size(); i++) {
    std::string::size_type equals_pos = parts[i].find_first_of('=');
    std::pair<std::string, std::string> value;
    if (equals_pos == std::string::npos) {
      value.first = parts[i];
      value.second = "";
    } else {
      value.first = parts[i].substr(0, equals_pos);
      value.second = parts[i].substr(equals_pos + 1);
    }
    output->push_back(value);
  }
}

CGenerator::CGenerator() {}
CGenerator::~CGenerator() {}

namespace {

// protobuf-c has no support for groups, which are what proto2 `group` fields
// and editions fields with features.message_encoding = DELIMITED become.
// Returns the first such field in `m` (or its nested messages), or NULL.
const google::protobuf::FieldDescriptor*
FindGroupField(const google::protobuf::Descriptor* m) {
  for (int i = 0; i < m->field_count(); i++)
    if (m->field(i)->type() == google::protobuf::FieldDescriptor::TYPE_GROUP)
      return m->field(i);
  for (int i = 0; i < m->extension_count(); i++)
    if (m->extension(i)->type() == google::protobuf::FieldDescriptor::TYPE_GROUP)
      return m->extension(i);
  for (int i = 0; i < m->nested_type_count(); i++) {
    const google::protobuf::FieldDescriptor* f = FindGroupField(m->nested_type(i));
    if (f != NULL)
      return f;
  }
  return NULL;
}

}  // namespace

namespace {

// The generator options, from the parameter of the protoc command line.
struct GeneratorOptions {
  std::string dllexport_decl;
  // The name of the source distribution that the files are part of: with it,
  // every file gets a manifest, and the run gets <tag>-manifests.pb-c.[ch].
  std::string manifest_tag;
};

bool ParseGeneratorOptions(const std::string& parameter, GeneratorOptions* out,
                           std::string* error) {
  std::vector<std::pair<std::string, std::string> > options;

  ParseOptions(parameter, &options);
  for (unsigned i = 0; i < options.size(); i++) {
    if (options[i].first == "dllexport_decl") {
      out->dllexport_decl = options[i].second;
    } else if (options[i].first == "manifest-tag") {
      const std::string& tag = options[i].second;
      bool ok = !tag.empty() && !isdigit(static_cast<unsigned char>(tag[0]));

      for (size_t k = 0; ok && k < tag.size(); k++)
        ok = isalnum(static_cast<unsigned char>(tag[k])) || tag[k] == '_';
      if (!ok) {
        *error = "manifest-tag must be a C identifier (letters, digits and "
                 "underscores, not starting with a digit), not \"" + tag + "\"";
        return false;
      }
      out->manifest_tag = tag;
    } else {
      *error = "Unknown generator option: " + options[i].first;
      return false;
    }
  }
  return true;
}

// <tag>-manifests.pb-c.h and .c: the manifests of all the files of the run
// (those that are generated), as an array.
void GenerateManifestsFiles(
    const std::vector<const google::protobuf::FileDescriptor*>& files,
    const std::string& tag,
    google::protobuf::compiler::GeneratorContext* context) {
  std::vector<const google::protobuf::FileDescriptor*> generated;
  std::string basename = tag + "-manifests.pb-c";
  std::string guard = "PROTOBUF_C_" + tag + "_MANIFESTS__INCLUDED";
  std::map<std::string, std::string> vars;

  for (size_t i = 0; i < files.size(); i++)
    if (!files[i]->options().GetExtension(pb_c_file).no_generate())
      generated.push_back(files[i]);
  for (size_t i = 0; i < guard.size(); i++)
    guard[i] = static_cast<char>(toupper(static_cast<unsigned char>(guard[i])));
  vars["tag"] = tag;
  vars["guard"] = guard;
  vars["basename"] = basename;
  vars["n"] = SimpleItoa(static_cast<int>(generated.size()));

  {
    std::unique_ptr<google::protobuf::io::ZeroCopyOutputStream> output(
      context->Open(basename + ".h"));
    google::protobuf::io::Printer printer(output.get(), '$');

    printer.Print(vars,
      "/* Generated by the protocol buffer compiler.  DO NOT EDIT! */\n"
      "/* The manifests of the .proto files compiled with manifest-tag=$tag$ */\n"
      "\n"
      "#ifndef $guard$\n"
      "#define $guard$\n"
      "\n"
      "#include <protobuf-c/protobuf-c-registry.h>\n"
      "\n"
      "PROTOBUF_C__BEGIN_DECLS\n"
      "\n"
      "/* The manifests, in the order that protoc was given the files. */\n"
      "extern const ProtobufCManifest *const $tag$__manifests[];\n"
      "extern const size_t $tag$__n_manifests;\n"
      "\n"
      "/* Adds the descriptors of all the files to the registry (as\n"
      " * protobuf_c_registry_add_manifests() does: all or none). */\n"
      "protobuf_c_boolean $tag$__register_all(ProtobufCRegistry *registry);\n"
      "\n"
      "PROTOBUF_C__END_DECLS\n"
      "\n"
      "#endif  /* $guard$ */\n");
  }
  {
    std::unique_ptr<google::protobuf::io::ZeroCopyOutputStream> output(
      context->Open(basename + ".c"));
    google::protobuf::io::Printer printer(output.get(), '$');

    printer.Print(vars,
      "/* Generated by the protocol buffer compiler.  DO NOT EDIT! */\n"
      "\n"
      "#include \"$basename$.h\"\n");
    for (size_t i = 0; i < generated.size(); i++)
      printer.Print("#include \"$file$.pb-c.h\"\n", "file", StripProto(generated[i]->name()));
    printer.Print("\n");
    if (generated.empty()) {
      printer.Print(vars, "const ProtobufCManifest *const $tag$__manifests[] = { NULL };\n");
    } else {
      printer.Print(vars, "const ProtobufCManifest *const $tag$__manifests[] =\n{\n");
      for (size_t i = 0; i < generated.size(); i++)
        printer.Print("  &$name$,\n", "name", ManifestName(tag, generated[i]));
      printer.Print("};\n");
    }
    printer.Print(vars, "const size_t $tag$__n_manifests = $n$;\n");
    printer.Print(vars,
      "\n"
      "protobuf_c_boolean\n"
      "$tag$__register_all(ProtobufCRegistry *registry)\n"
      "{\n"
      "  return protobuf_c_registry_add_manifests(registry, $tag$__n_manifests,\n"
      "                                           $tag$__manifests);\n"
      "}\n");
  }
}

}  // namespace

bool CGenerator::GenerateAll(
    const std::vector<const google::protobuf::FileDescriptor*>& files,
    const std::string& parameter,
    google::protobuf::compiler::GeneratorContext* generator_context,
    std::string* error) const {
  GeneratorOptions options;

  // the files themselves, one after the other (they read the options too)
  if (!CodeGenerator::GenerateAll(files, parameter, generator_context, error))
    return false;
  if (!ParseGeneratorOptions(parameter, &options, error))
    return false;
  if (!options.manifest_tag.empty())
    GenerateManifestsFiles(files, options.manifest_tag, generator_context);
  return true;
}

bool CGenerator::Generate(const google::protobuf::FileDescriptor* file,
                            const std::string& parameter,
                            google::protobuf::compiler::OutputDirectory* output_directory,
                            std::string* error) const {
  if (file->options().GetExtension(pb_c_file).no_generate())
    return true;

  {
    const google::protobuf::FieldDescriptor* group = NULL;
    for (int i = 0; group == NULL && i < file->message_type_count(); i++)
      group = FindGroupField(file->message_type(i));
    for (int i = 0; group == NULL && i < file->extension_count(); i++)
      if (file->extension(i)->type() == google::protobuf::FieldDescriptor::TYPE_GROUP)
        group = file->extension(i);
    if (group != NULL) {
      *error = "field " + std::string(group->full_name()) +
               " is a group (a proto2 `group`, or features.message_encoding = DELIMITED), "
               "which protobuf-c does not support";
      return false;
    }
  }

  // dllexport_decl: if it is passed to the compiler, we need to write it in
  // front of every symbol that should be exported if this .proto is compiled
  // into a Windows DLL.  E.g., if the user invokes the protocol compiler as:
  //   protoc --c_out=dllexport_decl=FOO_EXPORT:outdir foo.proto
  // FOO_EXPORT is a macro which should expand to __declspec(dllexport) or
  // __declspec(dllimport) depending on what is being compiled.
  //
  // manifest-tag: see GeneratorOptions.
  GeneratorOptions options;

  if (!ParseGeneratorOptions(parameter, &options, error))
    return false;
  const std::string& dllexport_decl = options.dllexport_decl;

  // -----------------------------------------------------------------

  std::string basename = StripProto(file->name());
  basename.append(".pb-c");

  FileGenerator file_generator(file, dllexport_decl, options.manifest_tag);

  // Generate header.
  {
    std::unique_ptr<google::protobuf::io::ZeroCopyOutputStream> output(
      output_directory->Open(basename + ".h"));
    google::protobuf::io::Printer printer(output.get(), '$');
    file_generator.GenerateHeader(&printer);
  }

  // Generate cc file.
  {
    std::unique_ptr<google::protobuf::io::ZeroCopyOutputStream> output(
      output_directory->Open(basename + ".c"));
    google::protobuf::io::Printer printer(output.get(), '$');
    file_generator.GenerateSource(&printer);
  }

  return true;
}

}  // namespace protobuf_c
