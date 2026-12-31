# =================================================================================================
# Copyright (C) 2026 GRAPE Contributors
# =================================================================================================

define_module_example(NAME example SOURCES example.cpp)
define_module_bench(
  NAME bench
  SOURCES bench.cpp
  PRIVATE_LINK_LIBS SDL3::SDL3)
