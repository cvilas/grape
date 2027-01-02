# =================================================================================================
# Copyright (C) 2025 GRAPE Contributors
# =================================================================================================

declare_module(
  NAME linalg
  DEPENDS_ON_MODULES "base;serdes"
  DEPENDS_ON_EXTERNAL_PROJECTS "")

# library sources
set(SOURCES)
set(PUBLIC_HEADERS include/grape/linalg/frames.h include/grape/linalg/matrix.h
                   include/grape/linalg/quaternion.h include/grape/linalg/serdes.h)

# library target
define_module_library(
  NAME linalg
  PUBLIC_LINK_LIBS "grape::base;grape::serdes"
  PRIVATE_LINK_LIBS ""
  SOURCES ${SOURCES}
  PUBLIC_HEADERS ${PUBLIC_HEADERS}
  PRIVATE_INCLUDE_PATHS ""
  SYSTEM_PRIVATE_INCLUDE_PATHS "")

# Subprojects
add_subdirectory(tests)
add_subdirectory(examples)
