# =================================================================================================
# Copyright (C) 2025 grapecam contributors
# =================================================================================================

declare_module(
  NAME rpi_camera
  DEPENDS_ON_MODULES "camera"
  DEPENDS_ON_EXTERNAL_PROJECTS "SDL3")

if(NOT ${CMAKE_SYSTEM_NAME} STREQUAL "Linux")
  message(STATUS "${MODULE_NAME}: Only supported on Linux. Bypassing module.")
  return()
endif()

find_package(SDL3 ${SDL3_VERSION_REQUIRED} REQUIRED)

set(LIBCAMERA_VERSION_REQUIRED "0.5")
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBCAMERA QUIET IMPORTED_TARGET libcamera>=${LIBCAMERA_VERSION_REQUIRED})

if(NOT LIBCAMERA_FOUND)
  message(WARNING "${MODULE_NAME}: Requires libcamera, which is not installed. Bypassing module.")
  return()
endif()
message(
  STATUS
    "${MODULE_NAME}: Using libcamera version: ${LIBCAMERA_VERSION} (${LIBCAMERA_LINK_LIBRARIES})")

# Extract path to libcamera library
set(LIBCAMERA_SO_PATH "libcamera_not_found")
foreach(LIB ${LIBCAMERA_LINK_LIBRARIES})
  string(FIND "${LIB}" "libcamera.so" FOUND_LIB)
  if(NOT ${FOUND_LIB} EQUAL -1)
    set(LIBCAMERA_SO_PATH "${LIB}")
    break()
  endif()
endforeach()

# Determine what standard library we are using
detect_cxx_stdlib()
if(USING_LIBSTDCXX)
  set(STDLIB_PATTERN "libstdc++")
elseif(USING_LIBCPP)
  set(STDLIB_PATTERN "libc++")
else()
  set(STDLIB_PATTERN "unknown_std_lib")
endif()

# Detect what standard library libcamera was built with
execute_process(
  COMMAND bash -c "ldd ${LIBCAMERA_SO_PATH} | grep -oE 'libc\\+\\+|libstdc\\+\\+' | sort -u"
  OUTPUT_VARIABLE LIBCAMERA_STDLIB
  OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)

# We must use the same standard library that libcamera uses, otherwise will have linker errors due
# to ABI incompatibility
if(NOT LIBCAMERA_STDLIB STREQUAL STDLIB_PATTERN)
  message(WARNING "${MODULE_NAME}: We are using C++ standard library '${STDLIB_PATTERN}' but \
  libcamera requires '${LIBCAMERA_STDLIB}'. Both are incompatible. Bypassing module")
  return()
endif()

set(HEADERS include/grape/rpi/camera.h)
set(SOURCES src/camera.cpp)

define_module_library(
  NAME rpi_camera
  SOURCES ${SOURCES}
  PUBLIC_HEADERS ${HEADERS}
  PUBLIC_LINK_LIBS "grape::camera;PkgConfig::LIBCAMERA"
  PRIVATE_LINK_LIBS "SDL3::SDL3")

# gcc 16 reports false array-bounds errors in code inlined from libcamera headers
target_compile_options(grape_rpi_camera PRIVATE $<$<CXX_COMPILER_ID:GNU>:-Wno-array-bounds>)

add_subdirectory(apps)
add_subdirectory(examples)
