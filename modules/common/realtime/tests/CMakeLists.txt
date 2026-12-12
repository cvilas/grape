# =================================================================================================
# Copyright (C) 2023 GRAPE Contributors
# =================================================================================================

define_module_test(NAME tests SOURCES mpscq_tests.cpp mutex_tests.cpp spmcq_tests.cpp
                                      thread_tests.cpp)

if(ENABLE_RTSAN)
  add_executable(grape_realtime_rtsan_probe EXCLUDE_FROM_ALL rtsan_probe.cpp)
  target_compile_options(grape_realtime_rtsan_probe
                         PRIVATE -Wno-function-effects -Wno-perf-constraint-implies-noexcept -O0)
  add_dependencies(tests grape_realtime_rtsan_probe)
  add_test(NAME grape_realtime_rtsan_probe COMMAND grape_realtime_rtsan_probe)
  set_tests_properties(grape_realtime_rtsan_probe
                       PROPERTIES PASS_REGULAR_EXPRESSION "RealtimeSanitizer: unsafe-library-call")
endif()
