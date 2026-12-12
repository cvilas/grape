# =================================================================================================
# Copyright (C) 2025 GRAPE Contributors
# =================================================================================================

find_package(Python REQUIRED COMPONENTS Interpreter)

set(SANITIZER_RUNTIME "")
if(ENABLE_ASAN)
  if(CMAKE_CXX_COMPILER_ID MATCHES Clang)
    execute_process(
      COMMAND ${CMAKE_CXX_COMPILER} -print-runtime-dir
      OUTPUT_VARIABLE SANITIZER_RUNTIME_DIR
      OUTPUT_STRIP_TRAILING_WHITESPACE
      RESULT_VARIABLE SANITIZER_RUNTIME_RESULT)
    file(GLOB SANITIZER_RUNTIMES "${SANITIZER_RUNTIME_DIR}/libclang_rt.asan*.so")
    if(SANITIZER_RUNTIME_RESULT EQUAL 0 AND SANITIZER_RUNTIMES)
      list(GET SANITIZER_RUNTIMES 0 SANITIZER_RUNTIME)
    endif()
  elseif(CMAKE_CXX_COMPILER_ID MATCHES GNU)
    execute_process(
      COMMAND ${CMAKE_CXX_COMPILER} -print-file-name=libasan.so
      OUTPUT_VARIABLE SANITIZER_RUNTIME
      OUTPUT_STRIP_TRAILING_WHITESPACE
      RESULT_VARIABLE SANITIZER_RUNTIME_RESULT)
  endif()
  if(NOT SANITIZER_RUNTIME_RESULT EQUAL 0 OR NOT EXISTS "${SANITIZER_RUNTIME}")
    message(FATAL_ERROR "AddressSanitizer runtime not found: ${SANITIZER_RUNTIME}")
  endif()
endif()

configure_file(${CMAKE_CURRENT_SOURCE_DIR}/run_py_test.sh.in
               ${CMAKE_CURRENT_BINARY_DIR}/run_py_test.sh @ONLY)

add_dependencies(tests grape_ipc_py) # Ensure bindings get built on tests target
add_test(NAME ${CMAKE_PROJECT_NAME}_${MODULE_NAME}_py_test
         COMMAND ${CMAKE_CURRENT_BINARY_DIR}/run_py_test.sh)
set_tests_properties(
  ${CMAKE_PROJECT_NAME}_${MODULE_NAME}_py_test
  PROPERTIES DEPENDS grape_ipc_py ${CMAKE_CURRENT_BINARY_DIR}/host_raw_pub_sub_test.py
             ${CMAKE_CURRENT_BINARY_DIR}/run_py_test.sh)
