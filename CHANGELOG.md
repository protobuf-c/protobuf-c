# Unreleased

## What's Changed
* New `ProtobufCError` (`protobuf-c/protobuf-c-error.h`, included by `protobuf-c.h`): a code, a message, and details keyed by a `ProtobufCErrorDetailKey`; `protobuf_c_error_init()`, `_clear()`, `_add_detail()` and `_get_detail()`.
* New `ProtobufCSecureBuffer` (`protobuf-c/protobuf-c-secure-buffer.h`): a `ProtobufCBuffer` that zeroes every block it gives up, for output that must not be left behind
* protoc-gen-c: Stop using FieldDescriptor::label(), which protobuf 34 removed (deprecated in 31); builds with protobuf 3.12 through 36 by @davebenson in https://github.com/protobuf-c/protobuf-c/pull/819
* Makefile.am: Uninstall the protoc-c and google/protobuf-c/protobuf-c.h links, which newer automake's distcheck reports as left behind by @davebenson in https://github.com/protobuf-c/protobuf-c/pull/819
* build.yml: Fix the MSVC job's package paths (protobuf 36.2, abseil 20250512.1) and move the multiarch jobs to run-on-arch-action v3 on Ubuntu 24.04 by @davebenson in https://github.com/protobuf-c/protobuf-c/pull/819

* Streaming RPCs and errors, in new service types; **`ProtobufCService`, `ProtobufCClosure`, `ProtobufCMethodDescriptor` and the code generated for them are unchanged** (and `stream` in a .proto file is still ignored by them), so code and `.pb-c.c` files made for 1.x keep working with this library, and this library's soname stays 1.
  * `ProtobufCAsyncSvc`: an instance of a service whose methods take callbacks and may stream. `invoke` takes a `ProtobufCAsyncInvokeData`; a call with one response ends in a `ProtobufCAsyncSvcClosure` with `(response, error, closure_data)`, exactly one of the first two non-NULL; the other kinds end in the `end()` or `error()` of a stream. `ProtobufCError` is a code (numbered as gRPC's status codes) and a message.
  * `ProtobufCSyncSvc`: the same methods for a caller that waits. A method with one response returns it (or an error), and one with many gives a `ProtobufCPullStream`.
  * `ProtobufCSvcDescriptor`: what these know about a service that a `ProtobufCServiceDescriptor` does not, namely which methods stream (`protobuf_c_svc_descriptor_method_flags()`), with a pointer to the `ProtobufCServiceDescriptor`. `ProtobufCServiceDescriptor` and `ProtobufCMethodDescriptor` are not changed.
  * The new types are in the new header `protobuf-c/protobuf-c-svc.h`, which generated headers include if the file has a service (`protobuf-c.h` is left as it was, except that it includes the new `protobuf-c-error.h`, which has `ProtobufCError`). Streams are in `protobuf-c/protobuf-c-streams.h`, which `protobuf-c-svc.h` includes: `ProtobufCPushStream` joins a producer and a consumer of a sequence of messages (with `pause()` and `cancel()`), and `ProtobufCPullStream` is its counterpart for sources where the consumer asks for each message.
  * `protoc-gen-c` makes, for each service and next to what it made before: `<service>__svc_descriptor`, `<Service>_AsyncSvc` with `<service>__async_svc_init()` and the `..._SVC_INIT` macros, callers `<service>__async_svc__<method>()`, and `<Service>_SyncSvc` with `<service>__sync_svc_init()` and callers `<service>__sync_svc__<method>()`. For each message it also makes `<Message>_AsyncSvcClosure`.
  * The new symbols are in `LIBPROTOBUF_C_1.6.0`; `libtool -version-info` is 2:0:1.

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
