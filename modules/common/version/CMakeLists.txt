# =================================================================================================
# Copyright (C) 2026 GRAPE Contributors
# =================================================================================================

declare_module(NAME version ALWAYS_BUILD NO_MODULE_DEPENDENCIES)

# generate version source
configure_file(src/version.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/version.cpp @ONLY)

# library sources
set(HEADERS include/grape/version.h)
set(SOURCES ${CMAKE_CURRENT_BINARY_DIR}/version.cpp)

# library target
define_module_library(
  NAME version
  PUBLIC_LINK_LIBS ""
  PRIVATE_LINK_LIBS ""
  SOURCES ${SOURCES}
  PUBLIC_HEADERS ${HEADERS}
  PRIVATE_INCLUDE_PATHS ""
  SYSTEM_PRIVATE_INCLUDE_PATHS "")

# Subprojects
add_subdirectory(apps)
