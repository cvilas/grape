# =================================================================================================
# Copyright (C) 2026 GRAPE Contributors
# =================================================================================================

define_module_test(
  NAME tests
  SOURCES components_tests.cpp
          config_tests.cpp
          estimator_tests.cpp
          kalman_update_tests.cpp
          observation_models_tests.cpp
          propagation_tests.cpp
          rings_tests.cpp
          so3_tests.cpp)
