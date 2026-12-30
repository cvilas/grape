# =================================================================================================
# Copyright (C) 2024 GRAPE Contributors
# =================================================================================================

# Standalone project, not part of the GRAPE build. See benchmarking.md for usage.
cmake_minimum_required(VERSION 3.28)
project(serdes_comparison LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

set(BENCHMARK_ENABLE_TESTING OFF)
set(BUILD_SHARED_LIBS OFF)
set(FLATBUFFERS_BUILD_TESTS OFF)

include(FetchContent)
FetchContent_Declare(
  benchmark
  GIT_REPOSITORY https://github.com/google/benchmark.git
  GIT_TAG v1.10.0
  GIT_SHALLOW TRUE)
FetchContent_Declare(
  fastcdr
  GIT_REPOSITORY https://github.com/eProsima/Fast-CDR.git
  GIT_TAG v2.5.0
  GIT_SHALLOW TRUE)
FetchContent_Declare(
  flatbuffers
  GIT_REPOSITORY https://github.com/google/flatbuffers.git
  GIT_TAG v26.12.11
  GIT_SHALLOW TRUE)
# Header-only: SOURCE_SUBDIR has no CMakeLists.txt, so that their build files are not used
FetchContent_Declare(
  msgpack
  GIT_REPOSITORY https://github.com/msgpack/msgpack-c.git
  GIT_TAG cpp-9.0.0
  GIT_SHALLOW TRUE
  SOURCE_SUBDIR include)
FetchContent_Declare(
  zpp_bits
  GIT_REPOSITORY https://github.com/eyalz800/zpp_bits.git
  GIT_TAG v4.7.8
  GIT_SHALLOW TRUE
  SOURCE_SUBDIR none)
FetchContent_MakeAvailable(benchmark fastcdr flatbuffers msgpack zpp_bits)
find_package(Protobuf CONFIG REQUIRED)

add_custom_command(
  OUTPUT bench_generated.h
  COMMAND flatc --cpp -o ${CMAKE_CURRENT_BINARY_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/bench.fbs
  DEPENDS flatc bench.fbs)

add_executable(bench bench.cpp bench.proto bench_generated.h)
protobuf_generate(TARGET bench)
target_compile_definitions(bench PRIVATE MSGPACK_NO_BOOST)
target_include_directories(
  bench PRIVATE ${CMAKE_CURRENT_BINARY_DIR} ../../include ../../../base/include
                ${msgpack_SOURCE_DIR}/include ${zpp_bits_SOURCE_DIR})
target_link_libraries(bench PRIVATE benchmark::benchmark fastcdr flatbuffers protobuf::libprotobuf)
