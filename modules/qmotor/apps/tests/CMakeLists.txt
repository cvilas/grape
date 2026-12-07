# =================================================================================================
# Copyright (C) 2026 GRAPE Contributors
# =================================================================================================

define_module_test(
  NAME tests
  SOURCES wire_tests.cpp
  PRIVATE_LINK_LIBS "grape::qmotor_core;grape::serdes")
