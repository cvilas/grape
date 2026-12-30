# =================================================================================================
# Copyright (C) 2026 GRAPE Contributors
# =================================================================================================

declare_module(
  NAME plot
  DEPENDS_ON_MODULES "base"
  DEPENDS_ON_EXTERNAL_PROJECTS "SDL3;SDL3_ttf")

find_package(SDL3 ${SDL3_VERSION_REQUIRED} REQUIRED)
find_package(SDL3_ttf ${SDL3_TTF_VERSION_REQUIRED} REQUIRED)

set(HEADERS include/grape/plot/style.h include/grape/plot/window.h include/grape/plot/trace.h)
set(SOURCES src/axis.h src/font.h src/font.cpp src/trace.cpp src/window.cpp)

define_module_library(
  NAME plot
  SOURCES ${SOURCES}
  PUBLIC_HEADERS ${HEADERS}
  PUBLIC_LINK_LIBS "grape::base"
  PRIVATE_LINK_LIBS "SDL3::SDL3;SDL3_ttf::SDL3_ttf")

add_subdirectory(examples)
add_subdirectory(tests)
