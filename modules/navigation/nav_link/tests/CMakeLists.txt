# =================================================================================================
# Copyright (C) 2027 GRAPE Contributors
# =================================================================================================

define_module_test(
  NAME tests
  SOURCES estimate_topic_tests.cpp
  PRIVATE_INCLUDE_PATHS ${MODULE_SOURCE_DIR}/apps
  PRIVATE_LINK_LIBS "grape::ipc;grape::nav_interface")
