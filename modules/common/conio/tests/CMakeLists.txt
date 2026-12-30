# =================================================================================================
# Copyright (C) 2023 GRAPE Contributors
# =================================================================================================

define_module_test(
  NAME tests
  SOURCES program_options_tests.cpp
  PUBLIC_INCLUDE_PATHS $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../include>
  PUBLIC_LINK_LIBS "")

# --help exits the program, so it is tested out of process
add_executable(grape_conio_help_probe EXCLUDE_FROM_ALL help_probe.cpp)
target_link_libraries(grape_conio_help_probe PRIVATE grape::conio)
add_dependencies(tests grape_conio_help_probe)
add_test(NAME grape_conio_help_exits_successfully COMMAND grape_conio_help_probe --help)
add_test(NAME grape_conio_help_lists_options COMMAND grape_conio_help_probe --help)
set_tests_properties(grape_conio_help_lists_options PROPERTIES PASS_REGULAR_EXPRESSION
                                                               "--required_key \\[required\\]")
