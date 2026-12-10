bin_PROGRAMS =
check_PROGRAMS =
noinst_PROGRAMS =
lib_LTLIBRARIES =
nobase_include_HEADERS =
pkgconfig_DATA =
BUILT_SOURCES =
TESTS =
CLEANFILES =
DISTCLEANFILES =
EXTRA_DIST =
ACLOCAL_AMFLAGS = -I m4 ${ACLOCAL_FLAGS}

EXTRA_DIST += LICENSE
EXTRA_DIST += README.md
EXTRA_DIST += CHANGELOG.md
EXTRA_DIST += ChangeLog.old

AM_CPPFLAGS = \
	-DPROTOBUF_C_TEXT_OPTIMIZED_FLOAT_PRINTING=1 \
	-include $(top_builddir)/config.h \
	-I${top_srcdir}/protobuf-c \
	-I${top_builddir} \
	-I${top_srcdir}
AM_CFLAGS = ${my_CFLAGS}
AM_LDFLAGS =

# code coverage

AM_CFLAGS += ${CODE_COVERAGE_CFLAGS}
AM_LDFLAGS += ${CODE_COVERAGE_LDFLAGS}
CODE_COVERAGE_LCOV_OPTIONS = --no-external
CODE_COVERAGE_IGNORE_PATTERN = "$(abs_top_builddir)/t/*"
@CODE_COVERAGE_RULES@

#
# libprotobuf-c
#

LIBPROTOBUF_C_CURRENT=2
LIBPROTOBUF_C_REVISION=0
LIBPROTOBUF_C_AGE=1

lib_LTLIBRARIES += \
	protobuf-c/libprotobuf-c.la

nobase_include_HEADERS += \
	protobuf-c/protobuf-c.h \
	protobuf-c/protobuf-c-registry.h \
	protobuf-c/protobuf-c-secure-buffer.h \
	protobuf-c/protobuf-c-error.h \
	protobuf-c/protobuf-c-streams.h \
	protobuf-c/protobuf-c-svc.h \
	protobuf-c/protobuf-c-json.h \
	protobuf-c/protobuf-c-text.h \
	protobuf-c/protobuf-c-text-print-helpers.h \
	protobuf-c/protobuf-c-yaml.h \
	protobuf-c/protobuf-c-message-unpack.h \
	protobuf-c/protobuf-c.proto

# google/protobuf/descriptor.proto, compiled into the library, so that the
# files that import it find <google/protobuf/descriptor.pb-c.h>
googleprotobufdir = $(includedir)/google/protobuf
googleprotobuf_HEADERS = \
	protobuf-c/google/protobuf/descriptor.pb-c.h
EXTRA_DIST += \
	protobuf-c/google/protobuf/descriptor.proto

protobuf_c_libprotobuf_c_la_SOURCES = \
	protobuf-c/protobuf-c.c \
	protobuf-c/protobuf-c.h \
	protobuf-c/protobuf-c-error.h \
	protobuf-c/protobuf-c-streams.c \
	protobuf-c/protobuf-c-streams.h \
	protobuf-c/protobuf-c-registry.c \
	protobuf-c/protobuf-c-registry.h \
	protobuf-c/protobuf-c-registry-internal.h \
	protobuf-c/protobuf-c-registry-parse.c \
	protobuf-c/protobuf-c-registry-build.c \
	protobuf-c/protobuf-c-registry-build.h \
	protobuf-c/protobuf-c-registry-descriptors.c \
	protobuf-c/protobuf-c-registry-describe.c \
	protobuf-c/google/protobuf/descriptor.pb-c.c \
	protobuf-c/google/protobuf/descriptor.pb-c.h \
	protobuf-c/protobuf-c-svc.c \
	protobuf-c/protobuf-c-svc.h \
	protobuf-c/protobuf-c-json-parser.c \
	protobuf-c/protobuf-c-json-builder.h \
	protobuf-c/protobuf-c-json-printer.c \
	protobuf-c/protobuf-c-json-printer-stream.c \
	protobuf-c/protobuf-c-json-printer-fractured.c \
	protobuf-c/protobuf-c-json-printer-internal.h \
	protobuf-c/protobuf-c-json-internal.h \
	protobuf-c/protobuf-c-json.h \
	protobuf-c/protobuf-c-yaml-printer.c \
	protobuf-c/protobuf-c-yaml.h \
	protobuf-c/protobuf-c-text-parser.c \
	protobuf-c/protobuf-c-text-printer.c \
	protobuf-c/protobuf-c-text-print-helpers.c \
	protobuf-c/protobuf-c-text-print-helpers.h \
	protobuf-c/protobuf-c-text-parse-helpers.c \
	protobuf-c/protobuf-c-text-parse-helpers.h \
	protobuf-c/protobuf-c-text-pow5-table.h \
	protobuf-c/protobuf-c-text-pow10-table.h \
	protobuf-c/protobuf-c-text.h \
	protobuf-c/protobuf-c-message-unpack.h \
	protobuf-c/protobuf-c-secure-buffer.c \
	protobuf-c/protobuf-c-secure-buffer.h

protobuf_c_libprotobuf_c_la_LIBADD = -lm

protobuf_c_libprotobuf_c_la_LDFLAGS = $(AM_LDFLAGS) \
	-version-info $(LIBPROTOBUF_C_CURRENT):$(LIBPROTOBUF_C_REVISION):$(LIBPROTOBUF_C_AGE) \
	-no-undefined

if HAVE_LD_VERSION_SCRIPT
protobuf_c_libprotobuf_c_la_LDFLAGS += \
    -Wl,--version-script=$(top_srcdir)/protobuf-c/libprotobuf-c.sym
else
protobuf_c_libprotobuf_c_la_LDFLAGS += \
    -export-symbols-regex "^(protobuf_c_[a-z].*|google__protobuf__.*)"
endif
EXTRA_DIST += protobuf-c/libprotobuf-c.sym

pkgconfig_DATA += protobuf-c/libprotobuf-c.pc
CLEANFILES += protobuf-c/libprotobuf-c.pc
EXTRA_DIST += protobuf-c/libprotobuf-c.pc.in

#
# protoc-gen-c
#

if BUILD_COMPILER

bin_PROGRAMS += protoc-gen-c/protoc-gen-c
protoc_gen_c_protoc_gen_c_SOURCES = \
	protoc-gen-c/c_bytes_field.cc \
	protoc-gen-c/c_bytes_field.h \
	protoc-gen-c/c_enum.cc \
	protoc-gen-c/c_enum.h \
	protoc-gen-c/c_enum_field.cc \
	protoc-gen-c/c_enum_field.h \
	protoc-gen-c/c_extension.cc \
	protoc-gen-c/c_extension.h \
	protoc-gen-c/c_field.cc \
	protoc-gen-c/c_field.h \
	protoc-gen-c/c_file.cc \
	protoc-gen-c/c_file.h \
	protoc-gen-c/c_generator.cc \
	protoc-gen-c/c_generator.h \
	protoc-gen-c/c_helpers.cc \
	protoc-gen-c/c_helpers.h \
	protoc-gen-c/c_message.cc \
	protoc-gen-c/c_message.h \
	protoc-gen-c/c_message_field.cc \
	protoc-gen-c/c_message_field.h \
	protoc-gen-c/c_primitive_field.cc \
	protoc-gen-c/c_primitive_field.h \
	protoc-gen-c/c_service.cc \
	protoc-gen-c/c_service.h \
	protoc-gen-c/c_string_field.cc \
	protoc-gen-c/c_string_field.h \
	protoc-gen-c/compat.h \
	protobuf-c/protobuf-c.pb.cc \
	protobuf-c/protobuf-c.pb.h \
	protoc-gen-c/main.cc
protoc_gen_c_protoc_gen_c_CXXFLAGS = \
	$(AM_CXXFLAGS) \
	$(protobuf_CFLAGS)
protoc_gen_c_protoc_gen_c_LDADD = \
	-lprotoc \
	$(protobuf_LIBS)

protobuf-c/protobuf-c.pb.cc protobuf-c/protobuf-c.pb.h: @PROTOC@ $(top_srcdir)/protobuf-c/protobuf-c.proto
	$(AM_V_GEN)@PROTOC@ -I$(top_srcdir) --cpp_out=$(top_builddir) $(top_srcdir)/protobuf-c/protobuf-c.proto

BUILT_SOURCES += \
		 protobuf-c/protobuf-c.pb.cc \
		 protobuf-c/protobuf-c.pb.h
#
# protoc-c compat link
#

install-exec-hook:
	rm -f $(DESTDIR)$(bindir)/protoc-c
	ln -s protoc-gen-c $(DESTDIR)$(bindir)/protoc-c

uninstall-hook:
	rm -f $(DESTDIR)$(bindir)/protoc-c
	rm -f $(DESTDIR)$(includedir)/google/protobuf-c/protobuf-c.h
	-rmdir $(DESTDIR)$(includedir)/google/protobuf-c
	-rmdir $(DESTDIR)$(includedir)/google

#
# protobuf-c tests
#

if CROSS_COMPILING
#
# skip tests on cross-compiling
#
else

LOG_COMPILER = $(VALGRIND)

check_PROGRAMS += \
	t/generated-code/test-generated-code \
	t/generated-code2/test-generated-code2 \
	t/generated-code3/test-generated-code3 \
	t/version/version

TESTS += \
	t/generated-code/test-generated-code \
	t/generated-code2/test-generated-code2 \
	t/generated-code3/test-generated-code3 \
	t/version/version

t_generated_code_test_generated_code_SOURCES = \
	t/generated-code/test-generated-code.c \
	t/test.pb-c.c
t_generated_code_test_generated_code_LDADD = \
	protobuf-c/libprotobuf-c.la

t_generated_code2_test_generated_code2_SOURCES = \
	t/generated-code2/test-generated-code2.c \
	t/test-full.pb-c.c \
	t/test-optimized.pb-c.c
t_generated_code2_test_generated_code2_LDADD = \
	protobuf-c/libprotobuf-c.la

t_generated_code3_test_generated_code3_CPPFLAGS = \
	-DPROTO3

t_generated_code3_test_generated_code3_SOURCES = \
	t/generated-code/test-generated-code.c \
	t/test-proto3.pb-c.c

t_generated_code3_test_generated_code3_LDADD = \
	protobuf-c/libprotobuf-c.la

noinst_PROGRAMS += \
	t/generated-code2/cxx-generate-packed-data

t_generated_code2_cxx_generate_packed_data_SOURCES = \
	t/generated-code2/cxx-generate-packed-data.cc \
	t/test-full.pb.cc \
	protobuf-c/protobuf-c.pb.cc
$(t_generated_code2_cxx_generate_packed_data_OBJECTS): t/test-full.pb.h
t_generated_code2_cxx_generate_packed_data_CXXFLAGS = \
	$(AM_CXXFLAGS) \
	$(protobuf_CFLAGS)
t_generated_code2_cxx_generate_packed_data_LDADD = \
	$(protobuf_LIBS)

t/test.pb-c.c t/test.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/test.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/test.proto

t/test-optimized.pb-c.c t/test-optimized.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/test-optimized.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/test-optimized.proto

t/test-full.pb-c.c t/test-full.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/test-full.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/test-full.proto

t/test-full.pb.cc t/test-full.pb.h: @PROTOC@ $(top_srcdir)/t/test-full.proto
	$(AM_V_GEN)@PROTOC@ -I$(top_srcdir) --cpp_out=$(top_builddir) $(top_srcdir)/t/test-full.proto

t/test-proto3.pb-c.c t/test-proto3.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/test-proto3.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/test-proto3.proto

t/generated-code2/test-full-cxx-output.inc: t/generated-code2/cxx-generate-packed-data$(EXEEXT)
	$(AM_V_GEN)$(top_builddir)/t/generated-code2/cxx-generate-packed-data$(EXEEXT) > $(top_builddir)/t/generated-code2/test-full-cxx-output.inc

BUILT_SOURCES += \
	t/test.pb-c.c t/test.pb-c.h \
	t/test-full.pb-c.c t/test-full.pb-c.h \
	t/test-optimized.pb-c.c t/test-optimized.pb-c.h \
	t/test-full.pb.cc t/test-full.pb.h \
	t/test-proto3.pb-c.c t/test-proto3.pb-c.h \
	t/generated-code2/test-full-cxx-output.inc

t_version_version_SOURCES = \
	t/version/version.c
t_version_version_LDADD = \
	protobuf-c/libprotobuf-c.la

# Manifests (generator option manifest-tag): three files in one run, which
# also makes mt-manifests.pb-c.[ch]; the test puts them in a registry
check_PROGRAMS += \
	t/manifest/manifest
TESTS += \
	t/manifest/manifest
t_manifest_manifest_SOURCES = \
	t/manifest/manifest.c \
	t/manifest/a.pb-c.c \
	t/manifest/b.pb-c.c \
	t/manifest/sub/c.pb-c.c \
	mt-manifests.pb-c.c
t_manifest_manifest_LDADD = \
	protobuf-c/libprotobuf-c.la
# one run makes all of them: a stamp stands for them
t/manifest/manifest.stamp: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/manifest/a.proto $(top_srcdir)/t/manifest/b.proto $(top_srcdir)/t/manifest/sub/c.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=manifest-tag=mt:$(top_builddir) $(top_srcdir)/t/manifest/a.proto $(top_srcdir)/t/manifest/b.proto $(top_srcdir)/t/manifest/sub/c.proto && touch $@
t/manifest/a.pb-c.c t/manifest/a.pb-c.h t/manifest/b.pb-c.c t/manifest/b.pb-c.h t/manifest/sub/c.pb-c.c t/manifest/sub/c.pb-c.h mt-manifests.pb-c.c mt-manifests.pb-c.h: t/manifest/manifest.stamp
BUILT_SOURCES += \
	t/manifest/manifest.stamp
CLEANFILES += \
	t/manifest/manifest.stamp \
	t/manifest/a.pb-c.c t/manifest/a.pb-c.h \
	t/manifest/b.pb-c.c t/manifest/b.pb-c.h \
	t/manifest/sub/c.pb-c.c t/manifest/sub/c.pb-c.h \
	mt-manifests.pb-c.c mt-manifests.pb-c.h
EXTRA_DIST += \
	t/manifest/a.proto t/manifest/b.proto t/manifest/sub/c.proto

# The type registry
check_PROGRAMS += \
	t/registry/registry
TESTS += \
	t/registry/registry
t_registry_registry_SOURCES = \
	t/registry/registry.c \
	t/registry/registry.pb-c.c \
	t/registry/registry-top.pb-c.c \
	t/registry/registry-root.pb-c.c
t_registry_registry_LDADD = \
	protobuf-c/libprotobuf-c.la
t/registry/registry.pb-c.c t/registry/registry.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/registry/registry.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/registry/registry.proto
t/registry/registry-top.pb-c.c t/registry/registry-top.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/registry/registry-top.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/registry/registry-top.proto
t/registry/registry-root.pb-c.c t/registry/registry-root.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/registry/registry-root.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/registry/registry-root.proto
BUILT_SOURCES += \
	t/registry/registry.pb-c.c t/registry/registry.pb-c.h \
	t/registry/registry-top.pb-c.c t/registry/registry-top.pb-c.h \
	t/registry/registry-root.pb-c.c t/registry/registry-root.pb-c.h
EXTRA_DIST += \
	t/registry/registry.proto \
	t/registry/registry-top.proto \
	t/registry/registry-root.proto \
	t/test-assert.h

# Descriptors described by descriptor.proto messages: against what protoc
# makes of the same files (which it also checks: see the test below)
check_PROGRAMS += \
	t/describe/describe
TESTS += \
	t/describe/describe
t_describe_describe_SOURCES = \
	t/describe/describe.c \
	t/describe/a1.pb-c.c \
	t/describe/a2.pb-c.c \
	t/describe/b1.pb-c.c \
	t/describe/b2.pb-c.c \
	t/describe/main.pb-c.c
t_describe_describe_LDADD = \
	protobuf-c/libprotobuf-c.la
# one run makes all of them: a stamp stands for them
t/describe/describe.stamp: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/describe/a1.proto $(top_srcdir)/t/describe/a2.proto $(top_srcdir)/t/describe/b1.proto $(top_srcdir)/t/describe/b2.proto $(top_srcdir)/t/describe/main.proto
	$(AM_V_GEN)$(MKDIR_P) t/describe && @PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) --include_imports --descriptor_set_out=t/describe/protoc.desc $(top_srcdir)/t/describe/a1.proto $(top_srcdir)/t/describe/a2.proto $(top_srcdir)/t/describe/b1.proto $(top_srcdir)/t/describe/b2.proto $(top_srcdir)/t/describe/main.proto && touch $@
t/describe/a1.pb-c.c t/describe/a1.pb-c.h t/describe/a2.pb-c.c t/describe/a2.pb-c.h t/describe/b1.pb-c.c t/describe/b1.pb-c.h t/describe/b2.pb-c.c t/describe/b2.pb-c.h t/describe/main.pb-c.c t/describe/main.pb-c.h t/describe/protoc.desc: t/describe/describe.stamp
BUILT_SOURCES += \
	t/describe/describe.stamp
CLEANFILES += \
	t/describe/describe.stamp t/describe/protoc.desc t/describe/ours.desc \
	t/describe/a1.pb-c.c t/describe/a1.pb-c.h t/describe/a2.pb-c.c t/describe/a2.pb-c.h \
	t/describe/b1.pb-c.c t/describe/b1.pb-c.h t/describe/b2.pb-c.c t/describe/b2.pb-c.h \
	t/describe/main.pb-c.c t/describe/main.pb-c.h
EXTRA_DIST += \
	t/describe/a1.proto t/describe/a2.proto t/describe/b1.proto \
	t/describe/b2.proto t/describe/main.proto

# The .proto parser, against generated code
check_PROGRAMS += \
	t/registry/parse
TESTS += \
	t/registry/parse
t_registry_parse_SOURCES = \
	t/registry/parse.c \
	t/registry/parse-proto2.pb-c.c \
	t/registry/all-types.pb-c.c
t_registry_parse_CPPFLAGS = $(AM_CPPFLAGS) -DSRCDIR=\"$(abs_srcdir)\"
t_registry_parse_LDADD = \
	protobuf-c/libprotobuf-c.la
t/registry/parse-proto2.pb-c.c t/registry/parse-proto2.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/registry/parse-proto2.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/registry/parse-proto2.proto
t/registry/all-types.pb-c.c t/registry/all-types.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/registry/all-types.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/registry/all-types.proto
BUILT_SOURCES += \
	t/registry/parse-proto2.pb-c.c t/registry/parse-proto2.pb-c.h \
	t/registry/all-types.pb-c.c t/registry/all-types.pb-c.h
EXTRA_DIST += \
	t/registry/parse-proto2.proto \
	t/registry/all-types.proto

# FileDescriptorSets that protoc writes (editions need protoc >= 27)
if TEST_EDITIONS
check_PROGRAMS += \
	t/registry/descriptors
TESTS += \
	t/registry/descriptors
t_registry_descriptors_SOURCES = \
	t/registry/descriptors.c \
	t/registry/svc.pb-c.c \
	t/registry/parse-proto2.pb-c.c \
	t/registry/all-types.pb-c.c
t_registry_descriptors_CPPFLAGS = $(AM_CPPFLAGS) -DSRCDIR=\"$(abs_srcdir)\"
t_registry_descriptors_LDADD = \
	protobuf-c/libprotobuf-c.la
t/registry/svc.pb-c.c t/registry/svc.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/registry/svc.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/registry/svc.proto
t/registry/svc.desc: $(top_srcdir)/t/registry/svc.proto $(top_srcdir)/t/registry/parse-proto2.proto $(top_srcdir)/t/registry/all-types.proto
	$(AM_V_GEN)$(MKDIR_P) t/registry && @PROTOC@ -I$(top_srcdir) --include_imports --descriptor_set_out=$@ $(top_srcdir)/t/registry/svc.proto $(top_srcdir)/t/registry/all-types.proto
t/registry/editions.desc: $(top_srcdir)/t/registry/editions.proto
	$(AM_V_GEN)$(MKDIR_P) t/registry && @PROTOC@ -I$(top_srcdir) --include_imports --descriptor_set_out=$@ $(top_srcdir)/t/registry/editions.proto
t/registry/group.desc: $(top_srcdir)/t/registry/group.proto
	$(AM_V_GEN)$(MKDIR_P) t/registry && @PROTOC@ -I$(top_srcdir) --include_imports --descriptor_set_out=$@ $(top_srcdir)/t/registry/group.proto
BUILT_SOURCES += \
	t/registry/svc.pb-c.c t/registry/svc.pb-c.h \
	t/registry/svc.desc t/registry/editions.desc t/registry/group.desc
CLEANFILES += \
	t/registry/svc.desc t/registry/editions.desc t/registry/group.desc
endif
EXTRA_DIST += \
	t/registry/svc.proto \
	t/registry/editions.proto \
	t/registry/group.proto \
	t/registry/descriptors.c

# Merging a message that has oneofs
check_PROGRAMS += \
	t/merge-oneof/merge-oneof
TESTS += \
	t/merge-oneof/merge-oneof
t_merge_oneof_merge_oneof_SOURCES = \
	t/merge-oneof/merge-oneof.c \
	t/merge-oneof/merge-oneof.pb-c.c
t_merge_oneof_merge_oneof_LDADD = \
	protobuf-c/libprotobuf-c.la
t/merge-oneof/merge-oneof.pb-c.c t/merge-oneof/merge-oneof.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/merge-oneof/merge-oneof.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/merge-oneof/merge-oneof.proto
BUILT_SOURCES += \
	t/merge-oneof/merge-oneof.pb-c.c t/merge-oneof/merge-oneof.pb-c.h
EXTRA_DIST += \
	t/merge-oneof/merge-oneof.proto

# A selected oneof member is written, even at its default
check_PROGRAMS += \
	t/oneof-default/oneof-default
TESTS += \
	t/oneof-default/oneof-default
t_oneof_default_oneof_default_SOURCES = \
	t/oneof-default/oneof-default.c \
	t/oneof-default/oneof-default.pb-c.c
t_oneof_default_oneof_default_LDADD = \
	protobuf-c/libprotobuf-c.la
t/oneof-default/oneof-default.pb-c.c t/oneof-default/oneof-default.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/oneof-default/oneof-default.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/oneof-default/oneof-default.proto
BUILT_SOURCES += \
	t/oneof-default/oneof-default.pb-c.c t/oneof-default/oneof-default.pb-c.h
EXTRA_DIST += \
	t/oneof-default/oneof-default.proto

# A bool must be a varint
check_PROGRAMS += \
	t/bool-wire-type/bool-wire-type
TESTS += \
	t/bool-wire-type/bool-wire-type
t_bool_wire_type_bool_wire_type_SOURCES = \
	t/bool-wire-type/bool-wire-type.c \
	t/bool-wire-type/bool-wire-type.pb-c.c
t_bool_wire_type_bool_wire_type_LDADD = \
	protobuf-c/libprotobuf-c.la
t/bool-wire-type/bool-wire-type.pb-c.c t/bool-wire-type/bool-wire-type.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/bool-wire-type/bool-wire-type.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/bool-wire-type/bool-wire-type.proto
BUILT_SOURCES += \
	t/bool-wire-type/bool-wire-type.pb-c.c t/bool-wire-type/bool-wire-type.pb-c.h
EXTRA_DIST += \
	t/bool-wire-type/bool-wire-type.proto

# The buffer that zeroes its memory
check_PROGRAMS += \
	t/secure-buffer/secure-buffer
TESTS += \
	t/secure-buffer/secure-buffer
t_secure_buffer_secure_buffer_SOURCES = \
	t/secure-buffer/secure-buffer.c
t_secure_buffer_secure_buffer_LDADD = \
	protobuf-c/libprotobuf-c.la

# JSON, text and YAML: helpers, the JSON builder, YAML, binary-data fields
check_PROGRAMS += \
	t/helpers/helpers \
	t/helpers/parse-helpers \
	t/json/builder \
	t/yaml/yaml \
	t/bd/bd
TESTS += \
	t/helpers/helpers \
	t/helpers/parse-helpers \
	t/json/builder \
	t/yaml/yaml \
	t/bd/bd
t_helpers_helpers_SOURCES = t/helpers/helpers.c
t_helpers_helpers_LDADD = protobuf-c/libprotobuf-c.la -lm
# these test the insides, which the shared library does not export
t_helpers_parse_helpers_SOURCES = \
	t/helpers/parse-helpers.c \
	protobuf-c/protobuf-c-text-parse-helpers.c
t_helpers_parse_helpers_CPPFLAGS = $(AM_CPPFLAGS)
t_helpers_parse_helpers_LDADD = protobuf-c/libprotobuf-c.la -lm
t_json_builder_SOURCES = \
	t/json/builder.c \
	protobuf-c/protobuf-c-json-parser.c \
	protobuf-c/protobuf-c-text-parse-helpers.c \
	t/json/json.pb-c.c \
	t/json/json-proto2.pb-c.c
t_json_builder_CPPFLAGS = $(AM_CPPFLAGS)
t_json_builder_LDADD = protobuf-c/libprotobuf-c.la -lm
t_yaml_yaml_SOURCES = \
	t/yaml/yaml.c \
	t/json/json.pb-c.c \
	t/json/json-proto2.pb-c.c
t_yaml_yaml_LDADD = protobuf-c/libprotobuf-c.la -lm
t_bd_bd_SOURCES = \
	t/bd/bd.c \
	t/bd/bd.pb-c.c \
	t/bd/bd-proto2.pb-c.c
t_bd_bd_LDADD = protobuf-c/libprotobuf-c.la
t/bd/bd.pb-c.c t/bd/bd.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/bd/bd.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/bd/bd.proto
t/bd/bd-proto2.pb-c.c t/bd/bd-proto2.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/bd/bd-proto2.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/bd/bd-proto2.proto
BUILT_SOURCES += \
	t/bd/bd.pb-c.c t/bd/bd.pb-c.h \
	t/bd/bd-proto2.pb-c.c t/bd/bd-proto2.pb-c.h
EXTRA_DIST += \
	t/bd/bd.proto \
	t/bd/bd-proto2.proto \
	t/json/builder-wkt.c

# Issue #204
check_PROGRAMS += \
	t/issue204/issue204
TESTS += \
	t/issue204/issue204
t_issue204_issue204_SOURCES = \
	t/issue204/issue204.c \
	t/issue204/issue204.pb-c.c
t_issue204_issue204_LDADD = \
	protobuf-c/libprotobuf-c.la
t/issue204/issue204.pb-c.c t/issue204/issue204.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/issue204/issue204.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/issue204/issue204.proto
BUILT_SOURCES += \
	t/issue204/issue204.pb-c.c t/issue204/issue204.pb-c.h
EXTRA_DIST += \
	t/issue204/issue204.proto

# Issue #220
check_PROGRAMS += \
	t/issue220/issue220
TESTS += \
	t/issue220/issue220
t_issue220_issue220_SOURCES = \
	t/issue220/issue220.c \
	t/issue220/issue220.pb-c.c
t_issue220_issue220_LDADD = \
	protobuf-c/libprotobuf-c.la
t/issue220/issue220.pb-c.c t/issue220/issue220.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/issue220/issue220.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/issue220/issue220.proto
BUILT_SOURCES += \
	t/issue220/issue220.pb-c.c t/issue220/issue220.pb-c.h
EXTRA_DIST += \
	t/issue220/issue220.proto

# Paths of 1.x that the other tests do not reach: malformed input, failing
# allocation, lookups that find nothing, a generated service's init and destroy
check_PROGRAMS += \
	t/coverage/coverage
TESTS += \
	t/coverage/coverage
t_coverage_coverage_SOURCES = \
	t/coverage/coverage.c \
	t/coverage/coverage.pb-c.c \
	t/test.pb-c.c \
	t/test-full.pb-c.c
t_coverage_coverage_LDADD = \
	protobuf-c/libprotobuf-c.la
t/coverage/coverage.pb-c.c t/coverage/coverage.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/coverage/coverage.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/coverage/coverage.proto
BUILT_SOURCES += \
	t/coverage/coverage.pb-c.c t/coverage/coverage.pb-c.h
EXTRA_DIST += \
	t/coverage/coverage.c \
	t/coverage/coverage.proto

# Issue #251
check_PROGRAMS += \
	t/issue251/issue251
TESTS += \
	t/issue251/issue251
t_issue251_issue251_SOURCES = \
	t/issue251/issue251.c \
	t/issue251/issue251.pb-c.c
t_issue251_issue251_LDADD = \
	protobuf-c/libprotobuf-c.la
t/issue251/issue251.pb-c.c t/issue251/issue251.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/issue251/issue251.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/issue251/issue251.proto
BUILT_SOURCES += \
	t/issue251/issue251.pb-c.c t/issue251/issue251.pb-c.h
EXTRA_DIST += \
	t/issue251/issue251.proto

# Issue #330
check_PROGRAMS += \
	t/issue330/issue330
TESTS += \
	t/issue330/issue330
t_issue330_issue330_SOURCES = \
	t/issue330/issue330.c \
	t/issue330/issue330.pb-c.c
t_issue330_issue330_LDADD = \
	protobuf-c/libprotobuf-c.la
t/issue330/issue330.pb-c.c t/issue330/issue330.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/issue330/issue330.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/issue330/issue330.proto
BUILT_SOURCES += \
	t/issue330/issue330.pb-c.c t/issue330/issue330.pb-c.h
EXTRA_DIST += \
	t/issue330/issue330.proto

t_issue330_issue330_SOURCES += \
	t/issue389/issue389.pb-c.c # Tack onto issue330 since there is no need for a separate binary here
t/issue389/issue389.pb-c.c t/issue389/issue389.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/issue389/issue389.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/issue389/issue389.proto
BUILT_SOURCES += \
	t/issue389/issue389.pb-c.c t/issue389/issue389.pb-c.h
EXTRA_DIST += \
	t/issue389/issue389.proto

# Issue #375
check_PROGRAMS += \
	t/issue375/issue375
TESTS += \
	t/issue375/issue375
t_issue375_issue375_SOURCES = \
	t/issue375/issue375.c \
	t/issue375/issue375.pb-c.c
t_issue375_issue375_LDADD = \
	protobuf-c/libprotobuf-c.la
t/issue375/issue375.pb-c.c t/issue375/issue375.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/issue375/issue375.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/issue375/issue375.proto
BUILT_SOURCES += \
	t/issue375/issue375.pb-c.c t/issue375/issue375.pb-c.h
EXTRA_DIST += \
	t/issue375/issue375.proto

# Issue #440
check_PROGRAMS += \
	t/issue440/issue440
TESTS += \
	t/issue440/issue440
t_issue440_issue440_SOURCES = \
	t/issue440/issue440.c \
	t/issue440/issue440.pb-c.c
t_issue440_issue440_LDADD = \
	protobuf-c/libprotobuf-c.la
t/issue440/issue440.pb-c.c t/issue440/issue440.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/issue440/issue440.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/issue440/issue440.proto
BUILT_SOURCES += \
	t/issue440/issue440.pb-c.c t/issue440/issue440.pb-c.h
EXTRA_DIST += \
	t/issue440/issue440.proto

# Issue #745
check_PROGRAMS += \
	t/issue745/issue745
TESTS += \
	t/issue745/issue745
t_issue745_issue745_SOURCES = \
	t/issue745/issue745.c \
	t/issue745/issue745.pb-c.c
t_issue745_issue745_LDADD = \
	protobuf-c/libprotobuf-c.la
t/issue745/issue745.pb-c.c t/issue745/issue745.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/issue745/issue745.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/issue745/issue745.proto
BUILT_SOURCES += \
	t/issue745/issue745.pb-c.c t/issue745/issue745.pb-c.h
EXTRA_DIST += \
	t/issue745/issue745.proto

# Issue #804
check_PROGRAMS += \
	t/issue804/issue804
TESTS += \
	t/issue804/issue804
t_issue804_issue804_SOURCES = \
	t/issue804/issue804.c \
	t/issue804/issue804.pb-c.c
t_issue804_issue804_LDADD = \
	protobuf-c/libprotobuf-c.la
t/issue804/issue804.pb-c.c t/issue804/issue804.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/issue804/issue804.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/issue804/issue804.proto
BUILT_SOURCES += \
	t/issue804/issue804.pb-c.c t/issue804/issue804.pb-c.h
EXTRA_DIST += \
	t/issue804/issue804.proto

# JSON and the text format of fields held as binary data
check_PROGRAMS += \
	t/binary-data/formats
TESTS += \
	t/binary-data/formats
t_binary_data_formats_SOURCES = \
	t/binary-data/formats.c \
	t/binary-data/binary-data.pb-c.c
t_binary_data_formats_LDADD = \
	protobuf-c/libprotobuf-c.la

# Generated unpack() functions that discard unknown fields
check_PROGRAMS += \
	t/discard-unknown/discard-unknown
TESTS += \
	t/discard-unknown/discard-unknown
t_discard_unknown_discard_unknown_SOURCES = \
	t/discard-unknown/discard-unknown.c \
	t/discard-unknown/discard-unknown.pb-c.c
t_discard_unknown_discard_unknown_LDADD = \
	protobuf-c/libprotobuf-c.la
t/discard-unknown/discard-unknown.pb-c.c t/discard-unknown/discard-unknown.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/discard-unknown/discard-unknown.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/discard-unknown/discard-unknown.proto
BUILT_SOURCES += \
	t/discard-unknown/discard-unknown.pb-c.c t/discard-unknown/discard-unknown.pb-c.h
EXTRA_DIST += \
	t/discard-unknown/discard-unknown.proto

# represented_as_binary_data
check_PROGRAMS += \
	t/binary-data/binary-data
TESTS += \
	t/binary-data/binary-data
t_binary_data_binary_data_SOURCES = \
	t/binary-data/binary-data.c \
	t/binary-data/binary-data.pb-c.c \
	t/binary-data/binary-data-proto2.pb-c.c \
	t/binary-data/no-default-instance.pb-c.c
t_binary_data_binary_data_LDADD = \
	protobuf-c/libprotobuf-c.la
t/binary-data/binary-data.pb-c.c t/binary-data/binary-data.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/binary-data/binary-data.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/binary-data/binary-data.proto
t/binary-data/no-default-instance.pb-c.c t/binary-data/no-default-instance.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/binary-data/no-default-instance.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/binary-data/no-default-instance.proto
t/binary-data/binary-data-proto2.pb-c.c t/binary-data/binary-data-proto2.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/binary-data/binary-data-proto2.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/binary-data/binary-data-proto2.proto
BUILT_SOURCES += \
	t/binary-data/binary-data.pb-c.c t/binary-data/binary-data.pb-c.h \
	t/binary-data/binary-data-proto2.pb-c.c t/binary-data/binary-data-proto2.pb-c.h \
	t/binary-data/no-default-instance.pb-c.c t/binary-data/no-default-instance.pb-c.h
EXTRA_DIST += \
	t/binary-data/binary-data.proto \
	t/binary-data/binary-data-proto2.proto \
	t/binary-data/no-default-instance.proto

endif # CROSS_COMPILING

endif # BUILD_COMPILER

EXTRA_DIST += \
	t/test.proto \
	t/test-full.proto \
	t/test-optimized.proto \
	t/test-proto3.proto \
	t/generated-code2/common-test-arrays.h

#
#

# Streaming service descriptors and dispatch
check_PROGRAMS += \
	t/streaming/streaming \
	t/streaming/sync-service
TESTS += \
	t/streaming/streaming \
	t/streaming/sync-service
t_streaming_sync_service_SOURCES = \
	t/streaming/sync-service.c \
	t/streaming/streaming.pb-c.c
t_streaming_sync_service_LDADD = \
	protobuf-c/libprotobuf-c.la
t_streaming_streaming_SOURCES = \
	t/streaming/streaming.c \
	t/streaming/streaming.pb-c.c
t_streaming_streaming_LDADD = \
	protobuf-c/libprotobuf-c.la
t/streaming/streaming.pb-c.c t/streaming/streaming.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/streaming/streaming.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/streaming/streaming.proto
BUILT_SOURCES += \
	t/streaming/streaming.pb-c.c t/streaming/streaming.pb-c.h
EXTRA_DIST += \
	t/streaming/streaming.proto
#

check_PROGRAMS += \
	t/defaults/defaults
TESTS += \
	t/defaults/defaults
t_defaults_defaults_SOURCES = \
	t/defaults/defaults.c \
	t/defaults/nonfinite.pb-c.c \
	t/defaults/optional3.pb-c.c
t_defaults_defaults_LDADD = \
	protobuf-c/libprotobuf-c.la
t/defaults/nonfinite.pb-c.c t/defaults/nonfinite.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/defaults/nonfinite.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/defaults/nonfinite.proto
t/defaults/optional3.pb-c.c t/defaults/optional3.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/defaults/optional3.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/defaults/optional3.proto
BUILT_SOURCES += \
	t/defaults/nonfinite.pb-c.c t/defaults/nonfinite.pb-c.h \
	t/defaults/optional3.pb-c.c t/defaults/optional3.pb-c.h
EXTRA_DIST += \
	t/defaults/nonfinite.proto \
	t/defaults/optional3.proto

# Text format
check_PROGRAMS += \
	t/text/text
TESTS += \
	t/text/text
t_text_text_SOURCES = \
	t/text/text.c \
	t/json/json.pb-c.c \
	t/json/json-proto2.pb-c.c
t_text_text_LDADD = \
	protobuf-c/libprotobuf-c.la
# JSON reader
check_PROGRAMS += \
	t/json/json
TESTS += \
	t/json/json
t_json_json_SOURCES = \
	t/json/json.c \
	t/test-optimized.pb-c.c \
	t/json/json.pb-c.c \
	t/json/json-proto2.pb-c.c
t_json_json_LDADD = \
	protobuf-c/libprotobuf-c.la
t/json/json.pb-c.c t/json/json.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/json/json.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/json/json.proto
t/json/json-proto2.pb-c.c t/json/json-proto2.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/json/json-proto2.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/json/json-proto2.proto
BUILT_SOURCES += \
	t/json/json.pb-c.c t/json/json.pb-c.h \
	t/json/json-proto2.pb-c.c t/json/json-proto2.pb-c.h
EXTRA_DIST += \
	t/json/json.proto \
	t/json/json-proto2.proto
# JSON well-known types (needs the .proto files that come with protoc)
if TEST_JSON_WKT
check_PROGRAMS += \
	t/json/json-wkt \
	t/json/builder-wkt \
	t/text/text-any
TESTS += \
	t/json/json-wkt \
	t/json/builder-wkt \
	t/text/text-any
t_json_builder_wkt_SOURCES = \
	t/json/builder-wkt.c \
	protobuf-c/protobuf-c-json-parser.c \
	protobuf-c/protobuf-c-text-parse-helpers.c \
	t/json/json-wkt.pb-c.c \
	t/json/json.pb-c.c \
	google/protobuf/any.pb-c.c \
	google/protobuf/duration.pb-c.c \
	google/protobuf/empty.pb-c.c \
	google/protobuf/field_mask.pb-c.c \
	google/protobuf/struct.pb-c.c \
	google/protobuf/timestamp.pb-c.c \
	google/protobuf/wrappers.pb-c.c
t_json_builder_wkt_CPPFLAGS = $(AM_CPPFLAGS)
t_json_builder_wkt_LDADD = protobuf-c/libprotobuf-c.la -lm
t_json_json_wkt_SOURCES = \
	t/json/json-wkt.c \
	t/json/json-wkt.pb-c.c \
	t/json/json.pb-c.c \
	google/protobuf/any.pb-c.c \
	google/protobuf/duration.pb-c.c \
	google/protobuf/empty.pb-c.c \
	google/protobuf/field_mask.pb-c.c \
	google/protobuf/struct.pb-c.c \
	google/protobuf/timestamp.pb-c.c \
	google/protobuf/wrappers.pb-c.c
t_json_json_wkt_LDADD = \
	protobuf-c/libprotobuf-c.la
t_text_text_any_SOURCES = \
	t/text/text-any.c \
	t/json/json-wkt.pb-c.c \
	t/json/json.pb-c.c \
	google/protobuf/any.pb-c.c \
	google/protobuf/duration.pb-c.c \
	google/protobuf/empty.pb-c.c \
	google/protobuf/field_mask.pb-c.c \
	google/protobuf/struct.pb-c.c \
	google/protobuf/timestamp.pb-c.c \
	google/protobuf/wrappers.pb-c.c
t_text_text_any_LDADD = \
	protobuf-c/libprotobuf-c.la
t/json/json-wkt.pb-c.c t/json/json-wkt.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/json/json-wkt.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/json/json-wkt.proto
google/protobuf/any.pb-c.c google/protobuf/any.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT)
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) google/protobuf/any.proto
google/protobuf/duration.pb-c.c google/protobuf/duration.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT)
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) google/protobuf/duration.proto
google/protobuf/empty.pb-c.c google/protobuf/empty.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT)
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) google/protobuf/empty.proto
google/protobuf/field_mask.pb-c.c google/protobuf/field_mask.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT)
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) google/protobuf/field_mask.proto
google/protobuf/struct.pb-c.c google/protobuf/struct.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT)
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) google/protobuf/struct.proto
google/protobuf/timestamp.pb-c.c google/protobuf/timestamp.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT)
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) google/protobuf/timestamp.proto
google/protobuf/wrappers.pb-c.c google/protobuf/wrappers.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT)
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) google/protobuf/wrappers.proto
BUILT_SOURCES += \
	t/json/json-wkt.pb-c.c t/json/json-wkt.pb-c.h \
	google/protobuf/any.pb-c.c google/protobuf/any.pb-c.h \
	google/protobuf/duration.pb-c.c google/protobuf/duration.pb-c.h \
	google/protobuf/empty.pb-c.c google/protobuf/empty.pb-c.h \
	google/protobuf/field_mask.pb-c.c google/protobuf/field_mask.pb-c.h \
	google/protobuf/struct.pb-c.c google/protobuf/struct.pb-c.h \
	google/protobuf/timestamp.pb-c.c google/protobuf/timestamp.pb-c.h \
	google/protobuf/wrappers.pb-c.c google/protobuf/wrappers.pb-c.h
CLEANFILES += \
	google/protobuf/any.pb-c.c google/protobuf/any.pb-c.h \
	google/protobuf/duration.pb-c.c google/protobuf/duration.pb-c.h \
	google/protobuf/empty.pb-c.c google/protobuf/empty.pb-c.h \
	google/protobuf/field_mask.pb-c.c google/protobuf/field_mask.pb-c.h \
	google/protobuf/struct.pb-c.c google/protobuf/struct.pb-c.h \
	google/protobuf/timestamp.pb-c.c google/protobuf/timestamp.pb-c.h \
	google/protobuf/wrappers.pb-c.c google/protobuf/wrappers.pb-c.h
endif
EXTRA_DIST += \
	t/json/json-wkt.proto
if TEST_EDITIONS
# Editions (requires a protoc that understands "edition = 2023")
check_PROGRAMS += \
	t/editions/editions
TESTS += \
	t/editions/editions
t_editions_editions_SOURCES = \
	t/editions/editions.c \
	t/editions/editions.pb-c.c \
	t/editions/editions-implicit.pb-c.c \
	t/editions/utf8-proto3.pb-c.c \
	t/editions/utf8-proto2.pb-c.c \
	t/editions/enums.pb-c.c \
	t/editions/enums-proto2.pb-c.c
t_editions_editions_LDADD = \
	protobuf-c/libprotobuf-c.la
t/editions/editions.pb-c.c t/editions/editions.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/editions/editions.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/editions/editions.proto
t/editions/editions-implicit.pb-c.c t/editions/editions-implicit.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/editions/editions-implicit.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/editions/editions-implicit.proto
t/editions/utf8-proto3.pb-c.c t/editions/utf8-proto3.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/editions/utf8-proto3.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/editions/utf8-proto3.proto
t/editions/utf8-proto2.pb-c.c t/editions/utf8-proto2.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/editions/utf8-proto2.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/editions/utf8-proto2.proto
t/editions/enums.pb-c.c t/editions/enums.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/editions/enums.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/editions/enums.proto
t/editions/enums-proto2.pb-c.c t/editions/enums-proto2.pb-c.h: $(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) $(top_srcdir)/t/editions/enums-proto2.proto
	$(AM_V_GEN)@PROTOC@ --plugin=protoc-gen-c=$(top_builddir)/protoc-gen-c/protoc-gen-c$(EXEEXT) -I$(top_srcdir) --c_out=$(top_builddir) $(top_srcdir)/t/editions/enums-proto2.proto
BUILT_SOURCES += \
	t/editions/editions.pb-c.c t/editions/editions.pb-c.h \
	t/editions/editions-implicit.pb-c.c t/editions/editions-implicit.pb-c.h \
	t/editions/utf8-proto3.pb-c.c t/editions/utf8-proto3.pb-c.h \
	t/editions/utf8-proto2.pb-c.c t/editions/utf8-proto2.pb-c.h \
	t/editions/enums.pb-c.c t/editions/enums.pb-c.h \
	t/editions/enums-proto2.pb-c.c t/editions/enums-proto2.pb-c.h
endif
EXTRA_DIST += \
	t/editions/editions.proto \
	t/editions/editions-implicit.proto \
	t/editions/utf8-proto3.proto \
	t/editions/utf8-proto2.proto \
	t/editions/enums.proto \
	t/editions/enums-proto2.proto

CLEANFILES += $(BUILT_SOURCES)

dist-hook:
	rm -f `find $(distdir) \( -name '*.pb-c.[ch]' -o -name '*.pb.cc' -o -name '*.pb.h' \) ! -path '$(distdir)/protobuf-c/google/protobuf/descriptor.pb-c.[ch]'`

install-data-hook:
	$(MKDIR_P) $(DESTDIR)$(includedir)/google/protobuf-c
	cd $(DESTDIR)$(includedir)/google/protobuf-c && rm -f protobuf-c.h
	cd $(DESTDIR)$(includedir)/google/protobuf-c && $(LN_S) ../../protobuf-c/protobuf-c.h protobuf-c.h

#
# documentation
#

if HAVE_DOXYGEN
stamp-html: $(DOXYGEN_INPUT_FILES) $(top_builddir)/Doxyfile $(top_srcdir)/DoxygenLayout.xml $(include_HEADERS) $(nobase_include_HEADERS)
	$(AM_V_GEN) $(DOXYGEN)
	@touch $@
html-local: stamp-html

clean-local:
	rm -rf $(top_builddir)/html $(top_builddir)/stamp-html
endif

EXTRA_DIST += Doxyfile.in
EXTRA_DIST += DoxygenLayout.xml
EXTRA_DIST += build-cmake/CMakeLists.txt
EXTRA_DIST += build-cmake/Config.cmake.in
