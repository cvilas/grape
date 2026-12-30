# =================================================================================================
# Copyright (C) 2025 GRAPE Contributors
# =================================================================================================

declare_module(
  NAME camera
  DEPENDS_ON_MODULES "utils;ipc;log;conio;script"
  DEPENDS_ON_EXTERNAL_PROJECTS "SDL3;lz4")

find_package(SDL3 ${SDL3_VERSION_REQUIRED} REQUIRED)
find_package(lz4 ${LZ4_VERSION_REQUIRED} REQUIRED)

set(HEADERS
    include/grape/camera/camera.h include/grape/camera/compressor.h
    include/grape/camera/decompressor.h include/grape/camera/display.h
    include/grape/camera/image_frame.h include/grape/camera/image_spec.h)

set(SOURCES src/camera.cpp src/compressor.cpp src/decompressor.cpp src/display.cpp
            src/image_frame.cpp)

define_module_library(
  NAME camera
  SOURCES ${SOURCES}
  PUBLIC_HEADERS ${HEADERS}
  PUBLIC_LINK_LIBS "grape::log"
  PRIVATE_LINK_LIBS "SDL3::SDL3;LZ4::lz4")

add_subdirectory(apps)
add_subdirectory(tests)
