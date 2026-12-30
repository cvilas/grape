# =================================================================================================
# Copyright (C) 2026 GRAPE Contributors
# =================================================================================================

define_module_test(
  NAME tests
  SOURCES tests.cpp
  PRIVATE_INCLUDE_PATHS ${CMAKE_CURRENT_SOURCE_DIR}/../src
  PRIVATE_LINK_LIBS SDL3::SDL3)
