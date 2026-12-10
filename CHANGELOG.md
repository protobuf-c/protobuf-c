# Unreleased

## What's Changed
* New `protobuf_c_message_unpack_with_options()` (`protobuf-c/protobuf-c-message-unpack.h`): a nesting limit (`max_depth`), what to do with unknown fields (`unknown_fields_policy`: keep, discard or fail), keeping fields with a mismatched wire type as unknown fields (`mismatched_as_unknown`), and a `ProtobufCError` saying why it failed.
* protoc-gen-c: New options `(pb_c_file).unknown_fields_policy` and, per message, `(pb_c_msg).unknown_fields_policy` (`UNKNOWN_FIELDS_KEEP`, `_DISCARD` or `_FAIL`): what the generated `unpack()` does with unknown fields. The setting of the message that `unpack()` is called for applies to everything inside it.
* protoc-gen-c: New options `(pb_c_file).gen_unpack_with_options` and, per message, `(pb_c_msg).gen_unpack_with_options`: also generate `<message>__unpack_with_options()`, taking a `ProtobufCUnpackOptions` and a `ProtobufCError`.
* **Behavior change:** `protobuf_c_message_unpack()` fails for a message with submessages nested more than 100 deep, which could overflow the stack.
* New `ProtobufCError` (`protobuf-c/protobuf-c-error.h`, included by `protobuf-c.h`): a code, a message, and details keyed by a `ProtobufCErrorDetailKey`; `protobuf_c_error_init()`, `_clear()`, `_add_detail()` and `_get_detail()`.
* New `ProtobufCSecureBuffer` (`protobuf-c/protobuf-c-secure-buffer.h`): a `ProtobufCBuffer` that zeroes every block it gives up, for output that must not be left behind
* protoc-gen-c: Stop using FieldDescriptor::label(), which protobuf 34 removed (deprecated in 31); builds with protobuf 3.12 through 36 by @davebenson in https://github.com/protobuf-c/protobuf-c/pull/819
* Makefile.am: Uninstall the protoc-c and google/protobuf-c/protobuf-c.h links, which newer automake's distcheck reports as left behind by @davebenson in https://github.com/protobuf-c/protobuf-c/pull/819
* build.yml: Fix the MSVC job's package paths (protobuf 36.2, abseil 20250512.1) and move the multiarch jobs to run-on-arch-action v3 on Ubuntu 24.04 by @davebenson in https://github.com/protobuf-c/protobuf-c/pull/819

# [1.5.2] - 2025-04-06

## What's Changed
* Chase compatibility issues with Google protobuf 30.0-rc1 by @edmonds in https://github.com/protobuf-c/protobuf-c/pull/762
* protoc-gen-c: Explicitly construct strings where needed for protobuf 30.x by @edmonds in https://github.com/protobuf-c/protobuf-c/pull/768

# [1.5.1] - 2025-02-01

## What's Changed
* CMakeList.txt: Remove double hyphens by @AlessandroBono in https://github.com/protobuf-c/protobuf-c/pull/699
* Makefile.am: Distribute missing Config.cmake.in by @AlessandroBono in https://github.com/protobuf-c/protobuf-c/pull/700
* protobuf_c_message_unpack(): Fix memory corruption by initializing unknown_fields pointer by @smuellerDD in https://github.com/protobuf-c/protobuf-c/pull/703
* Fix CI issues with CMake by @clementperon in https://github.com/protobuf-c/protobuf-c/pull/714
* build.yml: Install libtool on OS X by @edmonds in https://github.com/protobuf-c/protobuf-c/pull/717
* build.yml: Set "fail-fast: false" so we can tell which jobs are failing by @edmonds in https://github.com/protobuf-c/protobuf-c/pull/718
* Update actions by @AndrewQuijano in https://github.com/protobuf-c/protobuf-c/pull/740
* Miscellaneous CI updates by @edmonds in https://github.com/protobuf-c/protobuf-c/pull/747
* build.yml: Build on more pull request activity types by @edmonds in https://github.com/protobuf-c/protobuf-c/pull/751
* Chase compatibility issues with Google protobuf >= 26.0 by @edmonds in https://github.com/protobuf-c/protobuf-c/pull/711
* Clean CMake by @clementperon in https://github.com/protobuf-c/protobuf-c/pull/719
* build.yml: Update Windows dependencies (abseil, protobuf) by @edmonds in https://github.com/protobuf-c/protobuf-c/pull/753
* build.yml: Ubuntu: Add 22.04, 24.04 by @edmonds in https://github.com/protobuf-c/protobuf-c/pull/754
* Order oneof union members from largest to smallest by @edmonds in https://github.com/protobuf-c/protobuf-c/pull/755
* More renaming of `protoc-c` to `protoc-gen-c` by @edmonds in https://github.com/protobuf-c/protobuf-c/pull/756
* cmake: Fix build when using ninja and protobuf-c already installed by @edmonds in https://github.com/protobuf-c/protobuf-c/pull/757
* protoc-gen-c: Log a deprecation warning when invoked as `protoc-c` by @edmonds in https://github.com/protobuf-c/protobuf-c/pull/758
* build.yml: Try running multiarch builds on Debian bookworm by @edmonds in https://github.com/protobuf-c/protobuf-c/pull/759

# [1.5.0] - 2023-11-25

## What's Changed
* Makefile.am: change link order by @franksinankaya in https://github.com/protobuf-c/protobuf-c/pull/486
* GitHub actions fail on Windows due to missing unzip command by @britzl in https://github.com/protobuf-c/protobuf-c/pull/525
* Export and install CMake targets by @morrisonlevi in https://github.com/protobuf-c/protobuf-c/pull/472
* Use CMAKE_CURRENT_BINARY_DIR instead of CMAKE_BINARY_DIR by @KivApple in https://github.com/protobuf-c/protobuf-c/pull/482
* remove deprecated functionality by @aviborg in https://github.com/protobuf-c/protobuf-c/pull/542
* Avoid "unused variable" compiler warning by @rgriege in https://github.com/protobuf-c/protobuf-c/pull/545
* Update autotools by @AtariDreams in https://github.com/protobuf-c/protobuf-c/pull/550
* Support for new Google protobuf 22.x, 23.x releases by @edmonds in https://github.com/protobuf-c/protobuf-c/pull/673
* Miscellaneous fixes by @edmonds in https://github.com/protobuf-c/protobuf-c/pull/675
* Remove protobuf 2.x support by @edmonds in https://github.com/protobuf-c/protobuf-c/pull/676
* Silence some compiler diagnostics by @edmonds in https://github.com/protobuf-c/protobuf-c/pull/677
* Fixing MSVC build for Msbuild and Makefile generators by @MiguelBarro in https://github.com/protobuf-c/protobuf-c/pull/685
