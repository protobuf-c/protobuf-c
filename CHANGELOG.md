# Unreleased

## What's Changed
* New field flag `PROTOBUF_C_FIELD_FLAG_MAP`, set by `protoc-gen-c` on `map<K, V>` fields (which are repeated messages, as before), in a free bit of `flags`.
* protoc-gen-c: Support `edition = "2023"` .proto files (protoc >= 27). The resolved features (`ProtobufCFeatures`, 12 bytes, with room to grow in `reserved`) are recorded in message and enum descriptors (`features`), and in a field descriptor's new `ext` (`ProtobufCFieldDescriptorExt`: features that differ from the message's, and a `json_name` that is not the default) for a field that needs it, in slots that were `reserved`. Most descriptors, those of proto2 and proto3 files and of editions that keep the defaults, point to shared instances in the library, `protobuf_c_features_v2`, `protobuf_c_features_v3` and `protobuf_c_features_edition_2023`, so that generated code defines a `ProtobufCFeatures` of its own only for the other sets. Nothing changes for proto2 and proto3 files except those pointers. Groups and `DELIMITED` fields are rejected with an error naming the field, where they used to crash the plugin.
* protoc-gen-c: Stop using FieldDescriptor::label(), which protobuf 34 removed (deprecated in 31); builds with protobuf 3.12 through 36 by @davebenson in https://github.com/protobuf-c/protobuf-c/pull/819
* Makefile.am: Uninstall the protoc-c and google/protobuf-c/protobuf-c.h links, which newer automake's distcheck reports as left behind by @davebenson in https://github.com/protobuf-c/protobuf-c/pull/819
* build.yml: Fix the MSVC job's package paths (protobuf 36.2, abseil 20250512.1) and move the multiarch jobs to run-on-arch-action v3 on Ubuntu 24.04 by @davebenson in https://github.com/protobuf-c/protobuf-c/pull/819

* New `ProtobufCManifest` (`protobuf-c.h`): the messages, enums and services of the .proto files of a protoc run as lists, for code that has to enumerate types at run time (registries, reflection services). `protoc-gen-c` generates one when given the generator option `manifest-tag=<tag>` (the tag names your source distribution, so that manifests of different libraries do not clash): `<tag>-manifest.pb-c.[ch]` with `extern const ProtobufCManifest <tag>__manifest`, which names every descriptor explicitly. Nothing is added to the files' own headers and sources, and without the option the output is unchanged.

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
