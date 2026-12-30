# ==================================================================================================
# Copyright (C) 2018 GRAPE Contributors
# ==================================================================================================

include(CTest)

set(CMAKE_VERIFY_INTERFACE_HEADER_SETS ON)

# ==================================================================================================
# Global module tracking properties
define_property(GLOBAL PROPERTY DECLARED_MODULES)   # All modules found in the source tree
define_property(GLOBAL PROPERTY ENABLED_MODULES)    # Modules marked for build (direct + deps)
define_property(GLOBAL PROPERTY DEPENDEE_MODULES)   # Modules enabled as downstream dependees
define_property(GLOBAL PROPERTY CHANGED_MODULES)    # Modules with files changed (git diff)
define_property(GLOBAL PROPERTY EXTERNAL_PROJECTS)  # External projects required by enabled modules
set_property(GLOBAL PROPERTY DECLARED_MODULES "")
set_property(GLOBAL PROPERTY ENABLED_MODULES "")
set_property(GLOBAL PROPERTY DEPENDEE_MODULES "")
set_property(GLOBAL PROPERTY CHANGED_MODULES "")
set_property(GLOBAL PROPERTY EXTERNAL_PROJECTS "")

# ==================================================================================================
# (for internal use)
# Attach include-what-you-use to project targets when requested.
function(apply_iwyu target_name)
  if(ENABLE_IWYU AND IWYU_BIN)
    set_target_properties(${target_name} PROPERTIES CXX_INCLUDE_WHAT_YOU_USE "${IWYU_BIN}")
  endif()
endfunction()

# ==================================================================================================
# Function: enumerate_modules
#
# Description:
#  Recurses through the source tree and enumerate modules to build.
#
# Parameters:
#  ROOT_PATH: Top level path to begin enumeration from
#
function(enumerate_modules)
  set(flags "")
  set(single_opts ROOT_PATH)
  set(multi_opts "")
  cmake_parse_arguments(_ARG "${flags}" "${single_opts}" "${multi_opts}" ${ARGN})

  if(_ARG_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "Unparsed arguments: ${_ARG_UNPARSED_ARGUMENTS}")
  endif()

  if(NOT _ARG_ROOT_PATH)
    message(FATAL_ERROR "ROOT_PATH not specified.")
  endif()

  # Run through all module files collecting information about them
  set(module_paths)
  find_module_declarations(module_paths ROOT_PATH ${_ARG_ROOT_PATH})
  set(_MODULES_ENUMERATE_FLAG
      ON
      CACHE INTERNAL "Enumeration of modules in progress")
  message(STATUS "Enumerating modules")
  foreach(module IN LISTS module_paths)
    if(NOT ${module} STREQUAL ${CMAKE_CURRENT_LIST_FILE}) # avoid recursion
      message(VERBOSE "  Parsing ${module}")
      include(${module})
    endif()
  endforeach()
  set(_MODULES_ENUMERATE_FLAG
      OFF
      CACHE INTERNAL "")

  # Go through list of enabled modules and mark it and its dependencies to be built
  mark_modules_to_build()

  # print a summary of modules
  get_property(_declared_modules_list GLOBAL PROPERTY DECLARED_MODULES)
  get_property(_enabled_modules_list GLOBAL PROPERTY ENABLED_MODULES)
  get_property(_dependee_modules_list GLOBAL PROPERTY DEPENDEE_MODULES)
  get_property(_changed_modules_list GLOBAL PROPERTY CHANGED_MODULES)
  message(STATUS "Modules")
  foreach(module IN LISTS _declared_modules_list)
    if(module IN_LIST _changed_modules_list)
      set(reason_to_build "Enabled (changed)")
    elseif(BUILD_MODULE_${module})
      set(reason_to_build "Enabled")
    elseif(module IN_LIST _dependee_modules_list)
      set(reason_to_build "Enabled (dependee)")
    elseif(module IN_LIST _enabled_modules_list)
      set(reason_to_build "Enabled (dependency)")
    else()
      set(reason_to_build "Disabled")
    endif()
    message(STATUS "\t${module}: ${reason_to_build}")
  endforeach()
endfunction()

# ==================================================================================================
# Function: configure_modules
#
# Description:
#  Configures modules that have been marked to be built during enumeration. See enumerate_modules()
#
function(configure_modules)
  get_property(_enabled_modules_list GLOBAL PROPERTY ENABLED_MODULES)

  # Add each marked module into the build
  foreach(module IN LISTS _enabled_modules_list)
    message(VERBOSE "Adding subdirectory ${MODULE_${module}_PATH} for module ${module}")
    add_subdirectory(${MODULE_${module}_PATH})
  endforeach()

  # Generate input paths for source code documentation DOC_INPUT_PATHS DOC_EXAMPLE_PATHS
  set(DOC_INPUT_PATHS ${CMAKE_SOURCE_DIR}/docs ${CMAKE_SOURCE_DIR}/README.md)
  set(DOC_EXAMPLE_PATHS "")
  foreach(module IN LISTS _enabled_modules_list)
    set(DOC_INPUT_PATHS ${DOC_INPUT_PATHS} ${MODULE_${module}_PATH}/include
                        ${MODULE_${module}_PATH}/docs ${MODULE_${module}_PATH}/README.md)
    set(DOC_EXAMPLE_PATHS ${DOC_EXAMPLE_PATHS} ${MODULE_${module}_PATH}/examples)
  endforeach()
  string(REPLACE ";" " " DOC_INPUT_PATHS "${DOC_INPUT_PATHS}")
  string(REPLACE ";" " " DOC_EXAMPLE_PATHS "${DOC_EXAMPLE_PATHS}")

  # Create doxygen configuration for source code documentation generation
  configure_file(${GBS_TEMPLATES_DIR}/doxyfile.in ${CMAKE_BINARY_DIR}/doxyfile @ONLY)

  # Define installation rules for module targets
  install_modules()
endfunction()

# ==================================================================================================
# macro: declare_module
#
# Description:
#  Declares a module.
#
# Parameters:
#  NAME (required): A unique name for the module 
#  ALWAYS_BUILD (optional): If true, the module is always built, disregarding BUILD_MODULES setting
#  NO_MODULE_DEPENDENCIES (optional): If true, configure fails if any module dependencies are declared
#  DEPENDS_ON_MODULES (list): List of other modules that this module depends on
#  DEPENDS_ON_EXTERNAL_PROJECTS (list): List of tags to external projects that this module depends on
#
macro(declare_module)
  set(flags ALWAYS_BUILD NO_MODULE_DEPENDENCIES)
  set(single_opts NAME)
  set(multi_opts DEPENDS_ON_MODULES DEPENDS_ON_EXTERNAL_PROJECTS)

  cmake_parse_arguments(MODULE_ARG "${flags}" "${single_opts}" "${multi_opts}" ${ARGN})

  if(MODULE_ARG_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "Unparsed arguments: ${MODULE_ARG_UNPARSED_ARGUMENTS}")
  endif()

  if(NOT MODULE_ARG_NAME)
    message(FATAL_ERROR "NAME not specified")
  endif()

  if(MODULE_ARG_NO_MODULE_DEPENDENCIES AND MODULE_ARG_DEPENDS_ON_MODULES)
    message(FATAL_ERROR
            "Module \"${MODULE_ARG_NAME}\" must not declare any module dependencies")
  endif()

  # Either have it always build, or allow user to choose at configuration-time
  if(("${MODULE_ARG_NAME}" IN_LIST BUILD_MODULES)
     OR ("all" IN_LIST BUILD_MODULES)
     OR MODULE_ARG_ALWAYS_BUILD)
    # Explicitly disable modules
    if((NOT MODULE_ARG_ALWAYS_BUILD)
       AND DISABLE_MODULES
       AND "${MODULE_ARG_NAME}" IN_LIST DISABLE_MODULES)
      message("${MODULE_ARG_NAME} explicitly disabled")
    else()
      set(BUILD_MODULE_${MODULE_ARG_NAME} TRUE)
    endif()
  endif()

  # if we are just enumerating modules, then set module meta information and exit. create global
  # variables: DECLARED_MODULES MODULE_<module>_PATH MODULE_<module>_DEPENDS_ON
  if(_MODULES_ENUMERATE_FLAG)
    get_property(_declared_modules_list GLOBAL PROPERTY DECLARED_MODULES)
    if(${MODULE_ARG_NAME} IN_LIST _declared_modules_list)
      message(
        FATAL_ERROR
          "Another module named \"${MODULE_ARG_NAME}\" exists in ${MODULE_${MODULE_ARG_NAME}_PATH}")
    endif()
    set_property(GLOBAL APPEND PROPERTY DECLARED_MODULES ${MODULE_ARG_NAME})
    set(MODULE_${MODULE_ARG_NAME}_PATH
        "${CMAKE_CURRENT_LIST_DIR}"
        CACHE INTERNAL "location of ${MODULE_ARG_NAME}")
    set(MODULE_${MODULE_ARG_NAME}_DEPENDS_ON
        ${MODULE_ARG_DEPENDS_ON_MODULES}
        CACHE INTERNAL "Dependencies of ${MODULE_ARG_NAME}")
    set(MODULE_${MODULE_ARG_NAME}_EXTERNAL_PROJECT_DEPS
        ${MODULE_ARG_DEPENDS_ON_EXTERNAL_PROJECTS}
        CACHE INTERNAL "External project dependencies of ${MODULE_ARG_NAME}")

    # NOTE: Don't process the rest of the file in which this macro was called
    return()
  endif()

  # ----------------------------------------------------
  # NOTE: Now we are in the context of the current module (for instance, due to call to
  # add_subdirectory(this))
  # ----------------------------------------------------

  # Create a few variables available in the context of the currently executing module - MODULE_NAME
  # : Equivalent to PROJECT_NAME but for modules - MODULE_SOURCE_DIR   : Equivalent to
  # PROJECT_SOURCE_DIR but for modules
  set(MODULE_NAME ${MODULE_ARG_NAME})
  set(MODULE_SOURCE_DIR ${CMAKE_CURRENT_LIST_DIR})
  message(VERBOSE "Configuring module \"${MODULE_NAME}\" in ${MODULE_SOURCE_DIR}")

  # The following are populated by define_module_library
  set(MODULE_${MODULE_NAME}_LIB_TARGETS
      ""
      CACHE INTERNAL "Library targets in module ${MODULE_NAME}")
  set(MODULE_${MODULE_NAME}_EXE_TARGETS
      ""
      CACHE INTERNAL "Executable targets in module ${MODULE_NAME}")
endmacro()

#==================================================================================================
# Function: define_module_library
#
# Description:
#   Wraps CMake add_library and related functions/macros to generate libraries in a standardised
#   manner. Specifically:
#   - Creates library <project_name>_<library_name>
#   - Creates alias name <project_name>::<library_name>
#   - Note: A library target belongs to the enclosing module
#   - Note: A module can have multiple libraries
#
# Parameters:
#   NAME        : (string) Base name of the library. Eg: 'mylib' creates 'lib<project_name>_mylib.so/.a`
#   SOURCES     : (list) Source files to compile into the library above
#   PUBLIC_HEADERS : (list) Public headers installed and exported as a CMake HEADERS file set.
#   NOINSTALL   : (optional) Flag to tell the build system not to install the library on call to `make install`. Useful for libraries only usable in the build tree (Eg: helper libs for tests and examples)
#   [PRIVATE_INCLUDE_PATHS] : (list, optional) Privately included directories. See cmake documentation for 'PRIVATE' keyword in `target_include_directories`
#   [SYSTEM_PRIVATE_INCLUDE_PATHS] : (list, optional) Privately included system directories on some platforms. See 'SYSTEM' keyword in `target_include_directories`
#   [PUBLIC_LINK_LIBS] : (list, optional) Public link dependencies. See 'PUBLIC' keyword in `target_link_libraries`
#   [PRIVATE_LINK_LIBS]: (list, optional) Private link dependencies. See 'PRIVATE' keyword in `target_link_libraries`
#
function(define_module_library)
  set(flags NOINSTALL)
  set(single_opts NAME)
  set(multi_opts
      SOURCES
      PUBLIC_HEADERS
      PRIVATE_INCLUDE_PATHS
      SYSTEM_PRIVATE_INCLUDE_PATHS
      PUBLIC_LINK_LIBS
      PRIVATE_LINK_LIBS)

  cmake_parse_arguments(TARGET_ARG "${flags}" "${single_opts}" "${multi_opts}" ${ARGN})

  if(TARGET_ARG_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "Unparsed arguments: ${TARGET_ARG_UNPARSED_ARGUMENTS}")
  endif()

  if(NOT TARGET_ARG_NAME)
    message(FATAL_ERROR "Library name not specified")
  endif()
  if(NOT TARGET_ARG_PUBLIC_HEADERS)
    message(FATAL_ERROR "Public headers not specified")
  endif()

  set(LIBRARY_NAME ${CMAKE_PROJECT_NAME}_${TARGET_ARG_NAME})
  set(LIBRARY_EXPORT_NAME ${TARGET_ARG_NAME})
  set(LIBRARY_NAME_ALIAS ${CMAKE_PROJECT_NAME}::${TARGET_ARG_NAME})

  add_library(${LIBRARY_NAME} ${TARGET_ARG_SOURCES})
  add_library(${LIBRARY_NAME_ALIAS} ALIAS ${LIBRARY_NAME})

  if(NOT TARGET_ARG_NOINSTALL)
    set(MODULE_${MODULE_NAME}_LIB_TARGETS
        ${MODULE_${MODULE_NAME}_LIB_TARGETS} ${LIBRARY_NAME}
        CACHE INTERNAL "Library targets in module ${MODULE_NAME}")
  endif()

  target_include_directories(
    ${LIBRARY_NAME}
    PUBLIC $<BUILD_INTERFACE:${MODULE_SOURCE_DIR}/include>
           $<INSTALL_INTERFACE:include>
    PRIVATE ${TARGET_ARG_PRIVATE_INCLUDE_PATHS})

  target_include_directories(
    ${LIBRARY_NAME} SYSTEM
    PRIVATE ${TARGET_ARG_SYSTEM_PRIVATE_INCLUDE_PATHS})

  target_link_libraries(
    ${LIBRARY_NAME}
    PUBLIC ${TARGET_ARG_PUBLIC_LINK_LIBS}
    PRIVATE ${TARGET_ARG_PRIVATE_LINK_LIBS})

  target_sources(
    ${LIBRARY_NAME}
    PUBLIC
      FILE_SET public_headers
      TYPE HEADERS
      BASE_DIRS ${MODULE_SOURCE_DIR}/include
      FILES ${TARGET_ARG_PUBLIC_HEADERS})

  apply_clang_format(${LIBRARY_NAME})
  apply_iwyu(${LIBRARY_NAME})

  set_target_properties(
    ${LIBRARY_NAME}
    PROPERTIES VERSION ${VERSION}
               SOVERSION ${VERSION_MAJOR}
               EXPORT_NAME ${LIBRARY_EXPORT_NAME})

  # sometimes libraries have no cpp files. So this is needed
  set_target_properties(${LIBRARY_NAME} PROPERTIES LINKER_LANGUAGE CXX)
  set_target_properties(${LIBRARY_NAME} PROPERTIES INSTALL_RPATH "$ORIGIN:$ORIGIN/../${CMAKE_INSTALL_LIBDIR}")

endfunction()

#==================================================================================================
# (for internal use) Apply common include directory and link library settings to a target.
function(_gbs_apply_target_options target)
  set(_multi PUBLIC_INCLUDE_PATHS PRIVATE_INCLUDE_PATHS SYSTEM_PUBLIC_INCLUDE_PATHS
             SYSTEM_PRIVATE_INCLUDE_PATHS PUBLIC_LINK_LIBS PRIVATE_LINK_LIBS)
  cmake_parse_arguments(A "" "" "${_multi}" ${ARGN})
  target_include_directories(${target}
    PUBLIC  ${A_PUBLIC_INCLUDE_PATHS}
    PRIVATE ${A_PRIVATE_INCLUDE_PATHS})
  target_include_directories(${target} SYSTEM
    PUBLIC  ${A_SYSTEM_PUBLIC_INCLUDE_PATHS}
    PRIVATE ${A_SYSTEM_PRIVATE_INCLUDE_PATHS})
  target_link_libraries(${target}
    PUBLIC  ${A_PUBLIC_LINK_LIBS}
    PRIVATE ${A_PRIVATE_LINK_LIBS})
endfunction()

# ==================================================================================================
# Adds a custom target to group all example programs built on call to `make examples`. See
# `define_module_example`
add_custom_target(examples COMMENT "Build examples")

#==================================================================================================
# Function: define_module_example
#
# Description:
#  Defines an example program that is built on call to `make examples`.
# Note:
#  - This is essentially a convenient wrapper over CMake `add_executable`.
#  - Examples are not installed on call to `make install`
#  - Examples automatically link to libraries in the enclosing module
#  - A module can have multiple examples
#
# Parameters:
#   NAME        : (string) Name of the example program
#   SOURCES     : (list) Source files to compile
#   [PUBLIC_INCLUDE_PATHS] : (list, optional) Publicly included directories. See cmake documentation for 'PUBLIC' keyword in `target_include_directories`
#   [PRIVATE_INCLUDE_PATHS] : (list, optional) Privately included directories. See cmake documentation for 'PRIVATE' keyword in `target_include_directories`
#   [SYSTEM_PUBLIC_INCLUDE_PATHS] : (list, optional) Publicly included system directories on some platforms. See 'SYSTEM' keyword in `target_include_directories`
#   [SYSTEM_PRIVATE_INCLUDE_PATHS] : (list, optional) Privately included system directories on some platforms. See 'SYSTEM' keyword in `target_include_directories`
#   [PUBLIC_LINK_LIBS] : (list, optional) Public link dependencies. See 'PUBLIC' keyword in `target_link_libraries`
#   [PRIVATE_LINK_LIBS]: (list, optional) Private link dependencies. See 'PRIVATE' keyword in `target_link_libraries`
#
function(define_module_example)
  set(flags "")
  set(single_opts NAME)
  set(multi_opts SOURCES PUBLIC_INCLUDE_PATHS PRIVATE_INCLUDE_PATHS SYSTEM_PUBLIC_INCLUDE_PATHS 
      SYSTEM_PRIVATE_INCLUDE_PATHS PUBLIC_LINK_LIBS PRIVATE_LINK_LIBS)

  cmake_parse_arguments(TARGET_ARG "${flags}" "${single_opts}" "${multi_opts}" ${ARGN})

  if(TARGET_ARG_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "Unparsed arguments: ${TARGET_ARG_UNPARSED_ARGUMENTS}")
  endif()

  if(NOT TARGET_ARG_NAME)
    message(FATAL_ERROR "Executable name not specified")
  endif()

  set(TARGET_NAME ${CMAKE_PROJECT_NAME}_${MODULE_NAME}_${TARGET_ARG_NAME})

  add_executable(${TARGET_NAME} EXCLUDE_FROM_ALL ${TARGET_ARG_SOURCES})
  apply_clang_format(${TARGET_NAME})
  apply_iwyu(${TARGET_NAME})
  add_dependencies(examples ${TARGET_NAME}) # Set this example to be built on `make examples`

  _gbs_apply_target_options(${TARGET_NAME}
    PUBLIC_INCLUDE_PATHS         ${TARGET_ARG_PUBLIC_INCLUDE_PATHS}
    PRIVATE_INCLUDE_PATHS        ${TARGET_ARG_PRIVATE_INCLUDE_PATHS}
    SYSTEM_PUBLIC_INCLUDE_PATHS  ${TARGET_ARG_SYSTEM_PUBLIC_INCLUDE_PATHS}
    SYSTEM_PRIVATE_INCLUDE_PATHS ${TARGET_ARG_SYSTEM_PRIVATE_INCLUDE_PATHS}
    PUBLIC_LINK_LIBS             ${TARGET_ARG_PUBLIC_LINK_LIBS}
    PRIVATE_LINK_LIBS            ${MODULE_${MODULE_NAME}_LIB_TARGETS} ${TARGET_ARG_PRIVATE_LINK_LIBS})

endfunction()

#=================================================================================================
# Set up facilities for google benchmark framework
set(BENCHMARK_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
  benchmark
  URL ${CMAKE_SOURCE_DIR}/external/sources/benchmark-${BENCHMARK_VERSION_REQUIRED}.tar.gz
  EXCLUDE_FROM_ALL
  SYSTEM)
set(BENCHMARK_ENABLE_TESTING OFF CACHE INTERNAL "")
set(BENCHMARK_ENABLE_GTEST_TESTS OFF CACHE INTERNAL "")
FetchContent_MakeAvailable(benchmark)
target_compile_options(benchmark PRIVATE -w)
set_target_properties(benchmark PROPERTIES CXX_CLANG_TIDY "")

#==================================================================================================
# Function: define_module_bench
#
# Description:
#   Defines a Google Benchmark executable with the same arguments and build behaviour as
#   define_module_example. Automatically links benchmark::benchmark.
# Note:
#   - Benchmarks remain part of the examples target and are not installed.
#
function(define_module_bench)
  cmake_parse_arguments(BENCH_ARG "" "NAME" "" ${ARGN})
  define_module_example(${ARGN})

  set(TARGET_NAME ${CMAKE_PROJECT_NAME}_${MODULE_NAME}_${BENCH_ARG_NAME})
  target_link_libraries(${TARGET_NAME} PRIVATE benchmark::benchmark)
  if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    target_compile_options(${TARGET_NAME} PRIVATE -Wno-global-constructors)
  endif()
endfunction()

#==================================================================================================
# Function: define_module_app
#
# Description:
#   Define executable targets
# Note:
#   - An executable target belongs to the enclosing module
#   - A module can have multiple executables
#   - Executables are installed on call to `make install`
#
# Parameters:
#   NAME        : (string) Name of the executable
#   SOURCES     : (list) Source files to compile
#   [PUBLIC_INCLUDE_PATHS] : (list, optional) Publicly included directories. See cmake documentation for 'PUBLIC' keyword in `target_include_directories`
#   [PRIVATE_INCLUDE_PATHS] : (list, optional) Privately included directories. See cmake documentation for 'PRIVATE' keyword in `target_include_directories`
#   [SYSTEM_PUBLIC_INCLUDE_PATHS] : (list, optional) Publicly included system directories on some platforms. See 'SYSTEM' keyword in `target_include_directories`
#   [SYSTEM_PRIVATE_INCLUDE_PATHS] : (list, optional) Privately included system directories on some platforms. See 'SYSTEM' keyword in `target_include_directories`
#   [PUBLIC_LINK_LIBS] : (list, optional) Public link dependencies. See 'PUBLIC' keyword in `target_link_libraries`
#   [PRIVATE_LINK_LIBS]: (list, optional) Private link dependencies. See 'PRIVATE' keyword in `target_link_libraries`
#
function(define_module_app)
  set(flags "")
  set(single_opts NAME)
  set(multi_opts SOURCES PUBLIC_INCLUDE_PATHS PRIVATE_INCLUDE_PATHS SYSTEM_PUBLIC_INCLUDE_PATHS 
      SYSTEM_PRIVATE_INCLUDE_PATHS PUBLIC_LINK_LIBS PRIVATE_LINK_LIBS)

  cmake_parse_arguments(TARGET_ARG "${flags}" "${single_opts}" "${multi_opts}" ${ARGN})

  if(TARGET_ARG_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "Unparsed arguments: ${TARGET_ARG_UNPARSED_ARGUMENTS}")
  endif()

  if(NOT TARGET_ARG_NAME)
    message(FATAL_ERROR "Executable name not specified")
  endif()

  set(TARGET_NAME ${CMAKE_PROJECT_NAME}_${TARGET_ARG_NAME})

  add_executable(${TARGET_NAME} ${TARGET_ARG_SOURCES})
  apply_clang_format(${TARGET_NAME})
  apply_iwyu(${TARGET_NAME})

  set(MODULE_${MODULE_NAME}_EXE_TARGETS
      ${MODULE_${MODULE_NAME}_EXE_TARGETS} ${TARGET_NAME}
      CACHE INTERNAL "Targets in module ${MODULE_NAME}")

  _gbs_apply_target_options(${TARGET_NAME}
    PUBLIC_INCLUDE_PATHS         ${TARGET_ARG_PUBLIC_INCLUDE_PATHS}
    PRIVATE_INCLUDE_PATHS        ${TARGET_ARG_PRIVATE_INCLUDE_PATHS}
    SYSTEM_PUBLIC_INCLUDE_PATHS  ${TARGET_ARG_SYSTEM_PUBLIC_INCLUDE_PATHS}
    SYSTEM_PRIVATE_INCLUDE_PATHS ${TARGET_ARG_SYSTEM_PRIVATE_INCLUDE_PATHS}
    PUBLIC_LINK_LIBS             ${TARGET_ARG_PUBLIC_LINK_LIBS}
    PRIVATE_LINK_LIBS            ${MODULE_${MODULE_NAME}_LIB_TARGETS} ${TARGET_ARG_PRIVATE_LINK_LIBS})

  # Set rpath for installed executables, but not for statically linked ones (which will fail)
  get_target_property(${TARGET_NAME}_link_libs ${TARGET_NAME} LINK_LIBRARIES)
  if(NOT ${TARGET_NAME}_link_libs MATCHES "-static")
    set_target_properties(${TARGET_NAME} PROPERTIES INSTALL_RPATH "$ORIGIN:$ORIGIN/../${CMAKE_INSTALL_LIBDIR}")
  endif()

endfunction()

# ==================================================================================================
# Setup tests target

FetchContent_Declare(
  Catch2
  URL ${CMAKE_SOURCE_DIR}/external/sources/Catch2-${CATCH2_VERSION_REQUIRED}.tar.gz
  EXCLUDE_FROM_ALL
  SYSTEM)
FetchContent_MakeAvailable(Catch2)
target_compile_options(Catch2 PRIVATE -w)
set_target_properties(Catch2 PROPERTIES CXX_CLANG_TIDY "")
target_compile_options(Catch2WithMain PRIVATE -w)

# ==================================================================================================
# Adds a custom target to group all test programs built on call to `make tests`
add_custom_target(tests COMMENT "Build tests")

# ==================================================================================================
# Adds a custom convenience target to run all tests and generate report on 'make check'
add_custom_target(
  check
  COMMAND ${CMAKE_CTEST_COMMAND} --output-on-failure --output-log tests_log.txt --verbose --parallel
  WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
  COMMENT "Build and run tests")
add_dependencies(check tests) # `check` depends on `tests` target

#==================================================================================================
# Function: define_module_test
#
# Description:
#   Defines a 'test' program
# Note:
#   - A test program belongs to the enclosing module
#   - A module can have multiple tests
#   - Executables are not installed on call to `make install`
#
# Parameters:
#   NAME               : (string) Name of the test program
#   SOURCES            : (list) Source files to compile
#   [WORKING_DIRECTORY]: (string, optional) Working directory when the test is run
#   [PUBLIC_INCLUDE_PATHS] : (list, optional) Publicly included directories. See cmake documentation for 'PUBLIC' keyword in `target_include_directories`
#   [PRIVATE_INCLUDE_PATHS] : (list, optional) Privately included directories. See cmake documentation for 'PRIVATE' keyword in `target_include_directories`
#   [SYSTEM_PUBLIC_INCLUDE_PATHS] : (list, optional) Publicly included system directories on some platforms. See 'SYSTEM' keyword in `target_include_directories`
#   [SYSTEM_PRIVATE_INCLUDE_PATHS] : (list, optional) Privately included system directories on some platforms. See 'SYSTEM' keyword in `target_include_directories`
#   [PUBLIC_LINK_LIBS] : (list, optional) Public link dependencies. See 'PUBLIC' keyword in `target_link_libraries`
#   [PRIVATE_LINK_LIBS]: (list, optional) Private link dependencies. See 'PRIVATE' keyword in `target_link_libraries`
#
function(define_module_test)
  set(flags "")
  set(single_opts NAME WORKING_DIRECTORY)
  set(multi_opts SOURCES PUBLIC_INCLUDE_PATHS PRIVATE_INCLUDE_PATHS SYSTEM_PUBLIC_INCLUDE_PATHS 
      SYSTEM_PRIVATE_INCLUDE_PATHS PUBLIC_LINK_LIBS PRIVATE_LINK_LIBS)

  cmake_parse_arguments(TARGET_ARG "${flags}" "${single_opts}" "${multi_opts}" ${ARGN})

  if(TARGET_ARG_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "Unparsed arguments: ${TARGET_ARG_UNPARSED_ARGUMENTS}")
  endif()

  if(NOT TARGET_ARG_NAME)
    message(FATAL_ERROR "Executable name not specified")
  endif()

  set(TARGET_NAME ${CMAKE_PROJECT_NAME}_${MODULE_NAME}_${TARGET_ARG_NAME})

  add_executable(${TARGET_NAME} EXCLUDE_FROM_ALL ${TARGET_ARG_SOURCES}) # Don't build on `make`
  apply_clang_format(${TARGET_NAME})
  apply_iwyu(${TARGET_NAME})

  # Add to cmake tests (call using ctest)
  add_test(
    NAME ${TARGET_NAME}
    COMMAND ${TARGET_NAME}
    WORKING_DIRECTORY ${TARGET_ARG_WORKING_DIRECTORY})
  add_dependencies(tests ${TARGET_NAME}) # Set this to be built on `make tests`

  _gbs_apply_target_options(${TARGET_NAME}
    PUBLIC_INCLUDE_PATHS         ${TARGET_ARG_PUBLIC_INCLUDE_PATHS}
    PRIVATE_INCLUDE_PATHS        ${TARGET_ARG_PRIVATE_INCLUDE_PATHS}
    SYSTEM_PUBLIC_INCLUDE_PATHS  ${TARGET_ARG_SYSTEM_PUBLIC_INCLUDE_PATHS}
    SYSTEM_PRIVATE_INCLUDE_PATHS ${TARGET_ARG_SYSTEM_PRIVATE_INCLUDE_PATHS}
    PUBLIC_LINK_LIBS             ${TARGET_ARG_PUBLIC_LINK_LIBS}
    PRIVATE_LINK_LIBS            ${MODULE_${MODULE_NAME}_LIB_TARGETS} ${TARGET_ARG_PRIVATE_LINK_LIBS}
                                 Catch2::Catch2WithMain)

endfunction()

#==================================================================================================
# (for internal use)
# Create installation rules for library and executable targets in enabled modules
# Description:
#  Installs CMake config files to support calling find_package() in downstream projects. The 
#  following files are configured and installed in <installdir>/lib/cmake/<project>_<module>:
#  - <project>_<module>-config.cmake
#  - <project>_<module>-config-version.cmake
#  - <project>_<module>-targets.cmake
# Sets the file capabilities in an executable's INSTALL_FILE_CAPABILITIES property (eg:
# cap_sys_nice=ep) on its installed file. Capabilities do not survive packaging, so the pack target
# prints the setcap command to run once unpacked.
function(install_file_capabilities target)
  get_target_property(caps ${target} INSTALL_FILE_CAPABILITIES)
  if(NOT caps)
    return()
  endif()
  set(name $<TARGET_FILE_NAME:${target}>)
  install(CODE "
    if(\"\$ENV{DESTDIR}\" STREQUAL \"\")
      set(file \"\${CMAKE_INSTALL_PREFIX}/bin/${name}\")
      execute_process(COMMAND setcap ${caps} \${file} RESULT_VARIABLE rc ERROR_VARIABLE err
                      ERROR_STRIP_TRAILING_WHITESPACE)
      if(NOT rc EQUAL 0)
        message(WARNING \"Could not set ${caps} on \${file} (\${rc} \${err}). As root, run \"
                        \"'setcap ${caps} \${file}'\")
      endif()
    endif()" COMPONENT runtime)
  add_custom_command(TARGET pack POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E echo "Once unpacked, run: sudo setcap ${caps} <prefix>/bin/${name}"
    VERBATIM)
endfunction()

function(install_modules)
  get_property(_enabled_modules_list GLOBAL PROPERTY ENABLED_MODULES)
  foreach(module IN LISTS _enabled_modules_list)

    # These variables are copied into module-config.cmake.in to set up dependencies
    set(INSTALL_MODULE_NAME ${CMAKE_PROJECT_NAME}_${module})
    set(INSTALL_MODULE_LIB_TARGETS ${MODULE_${module}_LIB_TARGETS})
    set(INSTALL_MODULE_EXE_TARGETS ${MODULE_${module}_EXE_TARGETS})
    set(INSTALL_MODULE_INTERNAL_DEPENDENCIES ${MODULE_${module}_DEPENDS_ON})
    set(INSTALL_MODULE_EXTERNAL_DEPENDENCIES ${MODULE_${module}_EXTERNAL_PROJECT_DEPS})

    set(config_create_location ${CMAKE_LIBRARY_OUTPUT_DIRECTORY}/cmake/${INSTALL_MODULE_NAME})
    set(config_install_location ${CMAKE_INSTALL_LIBDIR}/cmake/${INSTALL_MODULE_NAME})

    # create package config information for third parties
    configure_package_config_file(
      ${GBS_TEMPLATES_DIR}/module-config.cmake.in
      ${config_create_location}/${INSTALL_MODULE_NAME}-config.cmake
      INSTALL_DESTINATION ${config_install_location}
      PATH_VARS CMAKE_INSTALL_FULL_INCLUDEDIR CMAKE_INSTALL_FULL_LIBDIR
      NO_SET_AND_CHECK_MACRO NO_CHECK_REQUIRED_COMPONENTS_MACRO)

    # create package version information
    write_basic_package_version_file(
      ${config_create_location}/${INSTALL_MODULE_NAME}-config-version.cmake
      VERSION ${VERSION}
      COMPATIBILITY AnyNewerVersion)

    # install config files (dev component: needed to use the package in downstream CMake projects)
    install(FILES "${config_create_location}/${INSTALL_MODULE_NAME}-config.cmake"
                  "${config_create_location}/${INSTALL_MODULE_NAME}-config-version.cmake"
            DESTINATION ${config_install_location}
            COMPONENT dev)

    # install package targets
    if(INSTALL_MODULE_LIB_TARGETS OR INSTALL_MODULE_EXE_TARGETS)
      message(VERBOSE "Module \"${module}\" installable targets:")
      message(VERBOSE "  Library targets\t : ${INSTALL_MODULE_LIB_TARGETS}")
      message(VERBOSE "  Executable targets\t : ${INSTALL_MODULE_EXE_TARGETS}")

      # runtime component: shared libraries and executables
      if(INSTALL_MODULE_EXE_TARGETS)
        install(TARGETS ${INSTALL_MODULE_EXE_TARGETS}
          EXPORT ${INSTALL_MODULE_NAME}-targets
          RUNTIME DESTINATION bin COMPONENT runtime)
        foreach(target IN LISTS INSTALL_MODULE_EXE_TARGETS)
          install_file_capabilities(${target})
        endforeach()
      endif()
      if(INSTALL_MODULE_LIB_TARGETS)
        install(TARGETS ${INSTALL_MODULE_LIB_TARGETS}
          EXPORT ${INSTALL_MODULE_NAME}-targets
          RUNTIME DESTINATION bin COMPONENT runtime
          LIBRARY DESTINATION lib COMPONENT runtime
          ARCHIVE DESTINATION lib COMPONENT dev
          FILE_SET public_headers DESTINATION include COMPONENT dev)
      endif()

      # dev component: export targets (for downstream find_package)
      install(EXPORT ${INSTALL_MODULE_NAME}-targets
        FILE ${INSTALL_MODULE_NAME}-targets.cmake
        NAMESPACE ${CMAKE_PROJECT_NAME}::
        DESTINATION ${config_install_location}
        COMPONENT dev)
    endif()

  endforeach()

  # configure the uninstaller script
  configure_file(${GBS_TEMPLATES_DIR}/uninstall.sh.in "${CMAKE_BINARY_DIR}/uninstall.sh" @ONLY)

  # install the uninstaller script
  install(
    FILES "${CMAKE_BINARY_DIR}/uninstall.sh"
    DESTINATION ${CMAKE_INSTALL_BINDIR}
    COMPONENT runtime
    PERMISSIONS
      OWNER_EXECUTE
      OWNER_READ
      OWNER_WRITE
      GROUP_READ
      GROUP_EXECUTE
      WORLD_READ
      WORLD_EXECUTE)

  # To support 'uninstall', process and append build manifest and set it to be installed too
  install(
    CODE "string(REPLACE \";\" \"\\n\" MY_CMAKE_INSTALL_MANIFEST_CONTENT \"\$\{CMAKE_INSTALL_MANIFEST_FILES\}\")\n\
  file(WRITE ${CMAKE_BINARY_DIR}/manifest.txt \"\$\{MY_CMAKE_INSTALL_MANIFEST_CONTENT\}\")"
    COMPONENT runtime)
  install(FILES "${CMAKE_BINARY_DIR}/manifest.txt" DESTINATION share/${CMAKE_PROJECT_NAME} COMPONENT runtime)

endfunction()

#==================================================================================================
# (for internal use)
# Recursively walk through dependencies of the given module and mark them for building.
# Set ENABLED_MODULES property to a list of modules that should be built. The list is sorted by
# modules dependencies, i.e. each module is preceded by its dependencies.
# Set EXTERNAL_PROJECTS property to a list of external projects required by the enabled modules.
function(mark_module_and_dependencies_to_build)
  set(flags "")
  set(single_opts MODULE_NAME)
  set(multi_opts "")
  cmake_parse_arguments(_ARG "${flags}" "${single_opts}" "${multi_opts}" ${ARGN})

  if(_ARG_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "Unparsed arguments: ${_ARG_UNPARSED_ARGUMENTS}")
  endif()

  if(NOT _ARG_MODULE_NAME)
    message(FATAL_ERROR "MODULE_NAME not specified.")
  endif()

  # Check if the module has been processed already (e.g. as a dependency of other module).
  get_property(WAS_PROCESSED GLOBAL PROPERTY MODULE_${_ARG_MODULE_NAME}_PROCESSED)
  if(WAS_PROCESSED)
    return()
  endif()

  define_property(
    GLOBAL
    PROPERTY MODULE_${_ARG_MODULE_NAME}_ALL_DEPS
    BRIEF_DOCS
      "A list of all module's dependencies sorted by depends-on attribute: the lower level dependencies go first"
    FULL_DOCS
      "A list of all module's dependencies sorted by depends-on attribute: the lower level dependencies go first"
  )

  # Recursively process all dependencies.
  foreach(dep IN LISTS MODULE_${_ARG_MODULE_NAME}_DEPENDS_ON)
    if(NOT EXISTS ${MODULE_${dep}_PATH})
      message(FATAL_ERROR "Module \"${_ARG_MODULE_NAME}\" internal dependency \"${dep}\" does not exist")
    endif()
    mark_module_and_dependencies_to_build(MODULE_NAME ${dep})

    # Set a corresponding global property to list of all modules that the module depends on,
    # directly or indirectly.
    get_property(MODULE_DEP_LIST GLOBAL PROPERTY MODULE_${dep}_ALL_DEPS)
    set_property(GLOBAL APPEND PROPERTY MODULE_${_ARG_MODULE_NAME}_ALL_DEPS ${MODULE_DEP_LIST})
    set_property(GLOBAL APPEND PROPERTY MODULE_${_ARG_MODULE_NAME}_ALL_DEPS ${dep})
  endforeach()

  # Populate the global list of external dependencies.
  get_property(_external_projects GLOBAL PROPERTY EXTERNAL_PROJECTS)
  list(APPEND _external_projects ${MODULE_${_ARG_MODULE_NAME}_EXTERNAL_PROJECT_DEPS})
  list(REMOVE_DUPLICATES _external_projects)
  set_property(GLOBAL PROPERTY EXTERNAL_PROJECTS ${_external_projects})

  # Construct a final deduplicated dependency list of the module.
  get_property(MODULE_DEP_LIST GLOBAL PROPERTY MODULE_${_ARG_MODULE_NAME}_ALL_DEPS)
  list(REMOVE_DUPLICATES MODULE_DEP_LIST)
  set_property(GLOBAL PROPERTY MODULE_${_ARG_MODULE_NAME}_ALL_DEPS ${MODULE_DEP_LIST})

  message(VERBOSE "Dependencies ${_ARG_MODULE_NAME}: ${MODULE_DEP_LIST}")

  # Populate the global list of enabled modules.
  get_property(_enabled_modules GLOBAL PROPERTY ENABLED_MODULES)
  list(APPEND _enabled_modules ${MODULE_DEP_LIST})
  list(APPEND _enabled_modules ${_ARG_MODULE_NAME})
  list(REMOVE_DUPLICATES _enabled_modules)
  set_property(GLOBAL PROPERTY ENABLED_MODULES ${_enabled_modules})

  set_property(GLOBAL PROPERTY MODULE_${_ARG_MODULE_NAME}_PROCESSED 1)
endfunction()

# ==================================================================================================
# (for internal use)
# Transitively find modules that depend on any currently-enabled module and mark them for build.
function(mark_downstream_dependees_to_build)
  get_property(_declared_modules GLOBAL PROPERTY DECLARED_MODULES)

  # Seed from explicitly requested modules. ALWAYS_BUILD modules are intentionally excluded.
  get_property(_changed_modules GLOBAL PROPERTY CHANGED_MODULES)
  set(_expansion_set ${BUILD_MODULES} ${_changed_modules})
  list(REMOVE_ITEM _expansion_set "all")
  list(REMOVE_DUPLICATES _expansion_set)

  # Fixed-point: a module is a dependee if any of its DEPENDS_ON entries is in the expansion set.
  # Guard on _expansion_set membership (not _enabled_modules) so that modules already enabled
  # as upstream deps of ALWAYS_BUILD modules are still added to the expansion set, allowing their
  # own dependees to be discovered in subsequent passes.
  set(changed TRUE)
  while(changed)
    set(changed FALSE)
    foreach(module IN LISTS _declared_modules)
      if(NOT "${module}" IN_LIST _expansion_set)
        foreach(dep IN LISTS MODULE_${module}_DEPENDS_ON)
          if("${dep}" IN_LIST _expansion_set)
            get_property(_enabled_modules GLOBAL PROPERTY ENABLED_MODULES)
            if(NOT "${module}" IN_LIST _enabled_modules)
              mark_module_and_dependencies_to_build(MODULE_NAME ${module})
            endif()
            set_property(GLOBAL APPEND PROPERTY DEPENDEE_MODULES ${module})
            list(APPEND _expansion_set ${module})
            set(changed TRUE)
            break()
          endif()
        endforeach()
      endif()
    endforeach()
  endwhile()
endfunction()

# ==================================================================================================
# (for internal use)
# Run git diff against the given ref, map changed file paths to declared module names, populate
# the CHANGED_MODULES global property, and mark each changed module for build.
function(compute_changed_modules GIT_REF)
  execute_process(
    COMMAND git diff --name-only ${GIT_REF}...HEAD
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    OUTPUT_VARIABLE _diff_output
    OUTPUT_STRIP_TRAILING_WHITESPACE
    RESULT_VARIABLE _git_result
    ERROR_VARIABLE _git_error)

  if(NOT _git_result EQUAL 0)
    message(FATAL_ERROR "BUILD_CHANGED_MODULES: git diff failed: ${_git_error}")
  endif()

  string(REPLACE "\n" ";" _changed_files "${_diff_output}")

  get_property(_declared_modules GLOBAL PROPERTY DECLARED_MODULES)
  set(_changed "")
  foreach(file IN LISTS _changed_files)
    foreach(module IN LISTS _declared_modules)
      file(RELATIVE_PATH _module_rel_path ${CMAKE_SOURCE_DIR} ${MODULE_${module}_PATH})
      if("${file}" MATCHES "^${_module_rel_path}/")
        list(APPEND _changed ${module})
        break()
      endif()
    endforeach()
  endforeach()
  list(REMOVE_DUPLICATES _changed)

  if(_changed)
    message(STATUS "BUILD_CHANGED_MODULES: changed modules: ${_changed}")
    set_property(GLOBAL PROPERTY CHANGED_MODULES ${_changed})
  else()
    message(STATUS "BUILD_CHANGED_MODULES: no module source files changed relative to ${GIT_REF}")
  endif()
endfunction()

# ==================================================================================================
# (for internal use) Walk through all enabled modules and their dependencies and mark them for
# building
function(mark_modules_to_build)
  if(BUILD_CHANGED_MODULES)
    compute_changed_modules(${BUILD_CHANGED_MODULES})
  endif()

  get_property(_declared_modules GLOBAL PROPERTY DECLARED_MODULES)
  get_property(_changed_modules GLOBAL PROPERTY CHANGED_MODULES)
  foreach(module IN LISTS _declared_modules)
    if(${BUILD_MODULE_${module}})
      mark_module_and_dependencies_to_build(MODULE_NAME ${module})
    elseif("${module}" IN_LIST _changed_modules)
      mark_module_and_dependencies_to_build(MODULE_NAME ${module})
    endif()
  endforeach()

  if(BUILD_DEPENDEES OR BUILD_CHANGED_MODULES)
    mark_downstream_dependees_to_build()
  endif()
endfunction()

# ==================================================================================================
# (for internal use) Recurse through directory tree and find all CMakeLists.txt files that contains
# module declaration
function(find_module_declarations result)
  set(flags "")
  set(single_opts ROOT_PATH)
  set(multi_opts "")

  # This is the regex string we search for in the files to find a module declaration
  set(declaration_search_regex "^declare_module\\(")

  cmake_parse_arguments(_ARG "${flags}" "${single_opts}" "${multi_opts}" ${ARGN})

  if(_ARG_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "Unparsed arguments: ${_ARG_UNPARSED_ARGUMENTS}")
  endif()

  if(NOT _ARG_ROOT_PATH)
    message(FATAL_ERROR "ROOT_PATH not specified.")
  endif()

  # * Find all cmakelists.txt recursively starting from specified path
  # * From these, extract those that contain 'declare_module' string
  file(GLOB_RECURSE _all_cmakelists CONFIGURE_DEPENDS "${_ARG_ROOT_PATH}/CMakeLists.txt")

  set(module_files_list)
  foreach(file ${_all_cmakelists})
    file(STRINGS "${file}" _lines REGEX ${declaration_search_regex})
    if(_lines)
      list(APPEND module_files_list "${file}")
    endif()
  endforeach()
  set(${result}
      ${module_files_list}
      PARENT_SCOPE)

endfunction()

# ==================================================================================================
# Documentation target (`make docs`)
#
# The following variables must be set for the documentation generation system to work
# DOC_INPUT_PATHS (set elsewhere) 
# DOC_EXAMPLE_PATHS (set elsewhere) 
# DOC_OUTPUT_PATH (set here)
#
if(NOT CMAKE_CROSSCOMPILING)
  find_package(Doxygen OPTIONAL_COMPONENTS doxygen dot mscgen dia)
  if(DOXYGEN_FOUND)
    set(DOC_OUTPUT_PATH ${CMAKE_BINARY_DIR}/docs/)
    file(MAKE_DIRECTORY ${DOC_OUTPUT_PATH})

    add_custom_target(
      docs
      COMMAND ${DOXYGEN_EXECUTABLE} ${CMAKE_BINARY_DIR}/doxyfile
      WORKING_DIRECTORY ${DOC_OUTPUT_PATH}
      SOURCES ""
      COMMENT "Generate API documentation"
      VERBATIM)

    # install(DIRECTORY ${DOC_OUTPUT_PATH} DESTINATION ${CMAKE_INSTALL_DOCDIR})
    message(STATUS "Documentation path: ${DOC_OUTPUT_PATH}")
    message(STATUS "To build documentation, call: cmake --build ${CMAKE_BINARY_DIR} --target docs")
  else()
    message(STATUS "Documentation ('make docs'): Not Available")
  endif(DOXYGEN_FOUND)
endif(NOT CMAKE_CROSSCOMPILING)

