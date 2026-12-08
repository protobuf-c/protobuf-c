# Not part of protobuf-c's build: configure this directory on its own, against
# an installed protobuf-c (found with pkg-config):
#
#   cmake -S benchmarks/json -B build-bench -DCMAKE_BUILD_TYPE=Release
#
# Benchmarks: bench-c always (with protoc and protoc-gen-c); bench-cpp if
# Google's C++ protobuf is installed. Generated code goes to <build>/bench/.
cmake_minimum_required(VERSION 3.16)
project(protobuf-c-benchmarks-json C CXX)
find_package(PkgConfig REQUIRED)
pkg_check_modules(PROTOBUF_C REQUIRED IMPORTED_TARGET libprotobuf-c)

find_program(PROTOC protoc)
pkg_get_variable(PROTOBUF_C_PREFIX libprotobuf-c prefix)
find_program(PROTOC_GEN_C protoc-gen-c HINTS ${PROTOBUF_C_PREFIX}/bin)
if(NOT PROTOC OR NOT PROTOC_GEN_C)
  message(FATAL_ERROR "BUILD_BENCHMARKS needs protoc and protoc-gen-c")
endif()

set(BENCH_GEN ${CMAKE_BINARY_DIR}/bench-gen)
file(MAKE_DIRECTORY ${BENCH_GEN}/bench)
set(BENCH_PROTO ${CMAKE_CURRENT_SOURCE_DIR}/bench.proto)

add_custom_command(OUTPUT ${BENCH_GEN}/bench/bench.pb-c.c ${BENCH_GEN}/bench/bench.pb-c.h
  COMMAND ${PROTOC} --plugin=protoc-gen-c=${PROTOC_GEN_C} -I${CMAKE_CURRENT_SOURCE_DIR}
          --c_out=${BENCH_GEN}/bench ${BENCH_PROTO}
  DEPENDS ${BENCH_PROTO})
add_executable(bench-c bench-c.c ${BENCH_GEN}/bench/bench.pb-c.c)
target_include_directories(bench-c PRIVATE ${BENCH_GEN})
# bench-c.c includes "bench/bench.pb-c.h"
target_link_libraries(bench-c PkgConfig::PROTOBUF_C)
set_target_properties(bench-c PROPERTIES C_STANDARD 99
                      RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

# Optimized even when the user did not pick a build type.
if(NOT CMAKE_BUILD_TYPE)
  message(STATUS "No CMAKE_BUILD_TYPE: the benchmarks are only meaningful with -DCMAKE_BUILD_TYPE=Release")
endif()

pkg_check_modules(PROTOBUF_CPP IMPORTED_TARGET protobuf)
if(PROTOBUF_CPP_FOUND)
  add_custom_command(OUTPUT ${BENCH_GEN}/bench/bench.pb.cc ${BENCH_GEN}/bench/bench.pb.h
    COMMAND ${PROTOC} -I${CMAKE_CURRENT_SOURCE_DIR} --cpp_out=${BENCH_GEN}/bench ${BENCH_PROTO}
    DEPENDS ${BENCH_PROTO})
  enable_language(CXX)
  add_executable(bench-cpp bench-cpp.cc ${BENCH_GEN}/bench/bench.pb.cc)
  target_include_directories(bench-cpp PRIVATE ${BENCH_GEN})
  target_link_libraries(bench-cpp PkgConfig::PROTOBUF_CPP)
  set_target_properties(bench-cpp PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON
                        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
else()
  message(STATUS "Google's C++ protobuf not found: not building bench-cpp")
endif()

# bench-yyjson: a protobuf-c <-> yyjson converter (protobuf-c-yyjson.c), if
# yyjson.h and yyjson.c can be found: -DYYJSON_DIR=<dir with yyjson.c and yyjson.h>
# (https://github.com/ibireme/yyjson, src/), or an installed yyjson.
set(YYJSON_DIR "" CACHE PATH "Directory with yyjson.c and yyjson.h, for bench-yyjson")
if(YYJSON_DIR AND EXISTS ${YYJSON_DIR}/yyjson.c AND EXISTS ${YYJSON_DIR}/yyjson.h)
  add_executable(bench-yyjson bench-yyjson.c protobuf-c-yyjson.c ${YYJSON_DIR}/yyjson.c
                 ${BENCH_GEN}/bench/bench.pb-c.c)
  target_include_directories(bench-yyjson PRIVATE ${BENCH_GEN} ${YYJSON_DIR}
                             ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(bench-yyjson PkgConfig::PROTOBUF_C)
  find_library(MATH_LIBRARY m)
  if(MATH_LIBRARY)
    target_link_libraries(bench-yyjson ${MATH_LIBRARY})
  endif()
  set_target_properties(bench-yyjson PROPERTIES C_STANDARD 99
                        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
else()
  message(STATUS "YYJSON_DIR not set (or no yyjson.c/yyjson.h in it): not building bench-yyjson")
endif()

# bench-simdjson: the reading half of the same converter on simdjson (C++), if
# simdjson.h and the library can be found (-DSIMDJSON_DIR=<prefix>, or a
# system/Homebrew install).
find_path(SIMDJSON_INCLUDE_DIR simdjson.h HINTS ${SIMDJSON_DIR}/include /opt/homebrew/include)
find_library(SIMDJSON_LIBRARY simdjson HINTS ${SIMDJSON_DIR}/lib /opt/homebrew/lib)
if(SIMDJSON_INCLUDE_DIR AND SIMDJSON_LIBRARY)
  enable_language(CXX)
  add_executable(bench-simdjson bench-simdjson.cc ${BENCH_GEN}/bench/bench.pb-c.c)
  # simdjson.h is a single header: take just it, for a Homebrew include directory
  # may also hold an older protobuf-c.h that would shadow the one in use.
  file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/simdjson-inc)
  configure_file(${SIMDJSON_INCLUDE_DIR}/simdjson.h ${CMAKE_BINARY_DIR}/simdjson-inc/simdjson.h COPYONLY)
  target_include_directories(bench-simdjson PRIVATE ${BENCH_GEN} ${CMAKE_BINARY_DIR}/simdjson-inc)
  target_link_libraries(bench-simdjson PkgConfig::PROTOBUF_C ${SIMDJSON_LIBRARY})
  set_target_properties(bench-simdjson PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON
                        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
else()
  message(STATUS "simdjson not found: not building bench-simdjson")
endif()
