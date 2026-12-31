# =================================================================================================
# Copyright (C) 2025 GRAPE Contributors
# =================================================================================================

define_module_test(NAME host_tests SOURCES tests.cpp)
define_module_test(NAME network_tests SOURCES tests.cpp)
target_compile_definitions(${CMAKE_PROJECT_NAME}_${MODULE_NAME}_network_tests
                           PRIVATE GRAPE_IPC_TEST_NETWORK_SCOPE)

if(ENABLE_TSAN)
  get_directory_property(IPC_TESTS TESTS)
  set_tests_properties(
    ${IPC_TESTS}
    PROPERTIES ENVIRONMENT_MODIFICATION
               "TSAN_OPTIONS=string_prepend:suppressions=${MODULE_SOURCE_DIR}/tsan.supp:")
endif()
