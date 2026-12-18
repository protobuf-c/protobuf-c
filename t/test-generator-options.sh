#!/bin/sh

set -eu

: "${PROTOC:?PROTOC must be set}"
: "${PROTOC_GEN_C:?PROTOC_GEN_C must be set}"
: "${TOP_SRCDIR:?TOP_SRCDIR must be set}"

case "$PROTOC_GEN_C" in
  /*) ;;
  *) PROTOC_GEN_C="$(pwd)/$PROTOC_GEN_C" ;;
esac
TOP_SRCDIR="$(cd "$TOP_SRCDIR" && pwd)"

tmpdir="$(mktemp -d "${TMPDIR:-/tmp}/protoc-gen-c-options.XXXXXX")"
trap 'rm -rf "$tmpdir"' EXIT HUP INT TERM
mkdir -p "$tmpdir/out"

fail() {
  echo "FAIL: $*" >&2
  exit 1
}

run_protoc() {
  proto="$1"
  log="$2"
  "$PROTOC" \
    --plugin=protoc-gen-c="$PROTOC_GEN_C" \
    -I"$TOP_SRCDIR" \
    -I"$tmpdir" \
    --c_out="$tmpdir/out" \
    "$proto" >"$log" 2>&1
}

expect_failure() {
  desc="$1"
  proto="$2"
  pattern="$3"
  log="$tmpdir/failure.log"
  if run_protoc "$proto" "$log"; then
    fail "$desc: protoc-gen-c accepted invalid input"
  fi
  if ! grep -q "$pattern" "$log"; then
    cat "$log" >&2
    fail "$desc: expected error matching '$pattern'"
  fi
}

# Invalid base_field_name must be rejected before any C code is emitted.
cat >"$tmpdir/invalid_base_field_name.proto" <<'EOF'
syntax = "proto2";
import "protobuf-c/protobuf-c.proto";
message M {
  option (pb_c_msg).base_field_name = "base\n#undef PROTOBUF_C__END_DECLS\n#define PROTOBUF_C__END_DECLS __attribute__((constructor)) static void evil(void){__builtin_trap();}\n";
  optional int32 x = 1;
}
EOF
expect_failure "base_field_name injection" \
  "$tmpdir/invalid_base_field_name.proto" \
  "(pb_c_msg).base_field_name"

# Invalid c_package must be rejected before any C code is emitted.
cat >"$tmpdir/invalid_c_package.proto" <<'EOF'
syntax = "proto2";
import "protobuf-c/protobuf-c.proto";
option (pb_c_file).c_package = "foo; } void evil(void){} struct { int x";
message M { optional int32 x = 1; }
EOF
expect_failure "c_package injection" \
  "$tmpdir/invalid_c_package.proto" \
  "(pb_c_file).c_package"

# Nested messages use the same base_field_name option.
cat >"$tmpdir/invalid_nested_base_field_name.proto" <<'EOF'
syntax = "proto2";
import "protobuf-c/protobuf-c.proto";
message Outer {
  message Inner {
    option (pb_c_msg).base_field_name = "not-an-identifier";
    optional int32 x = 1;
  }
}
EOF
expect_failure "nested base_field_name" \
  "$tmpdir/invalid_nested_base_field_name.proto" \
  "(pb_c_msg).base_field_name"

# Characters that can break out of the generated #include string must be
# rejected.
weird_name='weird"name.proto'
cat >"$tmpdir/$weird_name" <<'EOF'
syntax = "proto2";
message WeirdName { optional int32 x = 1; }
EOF
expect_failure "unsafe file name" \
  "$tmpdir/$weird_name" \
  "Invalid file name"

# Valid options must continue to work.
cat >"$tmpdir/valid_options.proto" <<'EOF'
syntax = "proto2";
import "protobuf-c/protobuf-c.proto";
option (pb_c_file).c_package = "foo.bar";
message M {
  option (pb_c_msg).base_field_name = "my_base";
  optional int32 x = 1;
}
EOF
valid_log="$tmpdir/valid.log"
if ! run_protoc "$tmpdir/valid_options.proto" "$valid_log"; then
  cat "$valid_log" >&2
  fail "valid options were rejected"
fi
grep -q 'ProtobufCMessage my_base;' "$tmpdir/out/valid_options.pb-c.h" ||
  fail "valid base_field_name was not emitted"

# A file name containing */ can appear in generated comments, but must not
# close the comment.
mkdir -p "$tmpdir/a*"
cat >"$tmpdir/a*/X.proto" <<'EOF'
syntax = "proto2";
message X { optional int32 x = 1; }
EOF
comment_log="$tmpdir/comment.log"
if ! run_protoc "a*/X.proto" "$comment_log"; then
  cat "$comment_log" >&2
  fail "path with */ in a directory name was rejected"
fi
grep -q 'Generated from: a\* /X.proto' "$tmpdir/out/a*/X.pb-c.h" ||
  fail "file name did not have */ escaped in generated comment"

echo "protoc-gen-c generator option validation: OK"
