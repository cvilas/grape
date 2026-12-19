# =================================================================================================
# Copyright (C) 2025 GRAPE Contributors
# =================================================================================================

define_module_test(NAME typed_pub_sub_test SOURCES typed_pub_sub_test.cpp)
define_module_test(NAME host_raw_pub_sub_test SOURCES raw_pub_sub_test.cpp)
define_module_test(NAME network_raw_pub_sub_test SOURCES raw_pub_sub_test.cpp)
target_compile_definitions(${CMAKE_PROJECT_NAME}_${MODULE_NAME}_network_raw_pub_sub_test
                           PRIVATE GRAPE_IPC_TEST_NETWORK_SCOPE)
define_module_test(NAME session_test SOURCES session_test.cpp)

if(ENABLE_TSAN)
  get_directory_property(IPC_TESTS TESTS)
  set_tests_properties(
    ${IPC_TESTS}
    PROPERTIES ENVIRONMENT_MODIFICATION
               "TSAN_OPTIONS=string_prepend:suppressions=${MODULE_SOURCE_DIR}/tsan.supp:")
endif()
