# =================================================================================================
# Copyright (C) 2026 GRAPE Contributors
# =================================================================================================

define_module_test(
  NAME tests
  SOURCES tests.cpp compass_tests.cpp conversions_tests.cpp hard_iron_tests.cpp
  PRIVATE_INCLUDE_PATHS ${MODULE_SOURCE_DIR}/apps/nav_driver
  PRIVATE_LINK_LIBS "grape::nav_interface")
