// The mutation API of the generator option `setters`; see SETTERS.md.

#ifndef PROTOBUF_C_PROTOC_GEN_C_C_SETTERS_H__
#define PROTOBUF_C_PROTOC_GEN_C_C_SETTERS_H__

#include <google/protobuf/descriptor.h>
#include <google/protobuf/io/printer.h>

namespace protobuf_c {

// Declarations of the functions of a message and of those nested in it, to go with
// its other methods.
void GenerateSetterDeclarations(const google::protobuf::Descriptor* message,
                                google::protobuf::io::Printer* printer);

// The static inline functions of every message of the file, nested ones included,
// for the end of its header.
void GenerateSetters(const google::protobuf::FileDescriptor* file,
                     google::protobuf::io::Printer* printer);

}  // namespace protobuf_c

#endif  // PROTOBUF_C_PROTOC_GEN_C_C_SETTERS_H__
