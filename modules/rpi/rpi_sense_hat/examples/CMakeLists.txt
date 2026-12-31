# =================================================================================================
# Copyright (C) 2026 GRAPE Contributors
# =================================================================================================

define_module_example(NAME humidity_example SOURCES humidity_example.cpp)
define_module_example(NAME pressure_example SOURCES pressure_example.cpp)
define_module_example(
  NAME imu_example
  SOURCES imu_example.cpp
  PRIVATE_LINK_LIBS grape::realtime)
define_module_example(NAME display_example SOURCES display_example.cpp)
