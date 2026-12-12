# =================================================================================================
# Copyright (C) 2025 GRAPE Contributors
# =================================================================================================

find_package(Python REQUIRED COMPONENTS Interpreter)

set(SANITIZER_RUNTIME "")
if(ENABLE_ASAN)
  set(SANITIZER_RT_NAME "asan")
elseif(ENABLE_TSAN)
  set(SANITIZER_RT_NAME "tsan")
endif()
if(SANITIZER_RT_NAME)
  if(CMAKE_CXX_COMPILER_ID MATCHES Clang)
    execute_process(
      COMMAND ${CMAKE_CXX_COMPILER} -print-runtime-dir
      OUTPUT_VARIABLE SANITIZER_RUNTIME_DIR
      OUTPUT_STRIP_TRAILING_WHITESPACE
      RESULT_VARIABLE SANITIZER_RUNTIME_RESULT)
    foreach(name "libclang_rt.${SANITIZER_RT_NAME}.so"
                 "libclang_rt.${SANITIZER_RT_NAME}-${CMAKE_SYSTEM_PROCESSOR}.so")
      if(EXISTS "${SANITIZER_RUNTIME_DIR}/${name}")
        set(SANITIZER_RUNTIME "${SANITIZER_RUNTIME_DIR}/${name}")
        break()
      endif()
    endforeach()
  elseif(CMAKE_CXX_COMPILER_ID MATCHES GNU)
    execute_process(
      COMMAND ${CMAKE_CXX_COMPILER} -print-file-name=lib${SANITIZER_RT_NAME}.so
      OUTPUT_VARIABLE SANITIZER_RUNTIME
      OUTPUT_STRIP_TRAILING_WHITESPACE
      RESULT_VARIABLE SANITIZER_RUNTIME_RESULT)
  endif()
  if(NOT SANITIZER_RUNTIME_RESULT EQUAL 0 OR NOT EXISTS "${SANITIZER_RUNTIME}")
    message(FATAL_ERROR "Sanitizer runtime not found: ${SANITIZER_RUNTIME}")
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
if(ENABLE_TSAN)
  set_tests_properties(
    ${CMAKE_PROJECT_NAME}_${MODULE_NAME}_py_test
    PROPERTIES ENVIRONMENT_MODIFICATION
               "TSAN_OPTIONS=string_prepend:suppressions=${MODULE_SOURCE_DIR}/tsan.supp:")
endif()
