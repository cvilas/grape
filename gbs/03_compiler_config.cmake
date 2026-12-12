# =================================================================================================
# Copyright (C) 2018 GRAPE Contributors
# =================================================================================================

set(CMAKE_EXPORT_COMPILE_COMMANDS ON) # required by source analysis tools

# Build shared libraries by default
option(BUILD_SHARED_LIBS "Build shared libraries" ON)

# Baseline compiler warning settings for project and external targets
set(THIRD_PARTY_COMPILER_WARNINGS -Wall -Wextra -Wpedantic)
add_compile_options(${THIRD_PARTY_COMPILER_WARNINGS} -Werror)

# clang warnings
set(CLANG_WARNINGS -Weverything
  -Wno-c++23-compat
  -Wno-c++20-compat
  -Wno-pre-c++23-compat-pedantic
  -Wno-pre-c++20-compat-pedantic
  -Wno-pre-c++17-compat
  -Wno-c++98-compat
  -Wno-c++98-compat-pedantic
  -Wno-unsafe-buffer-usage
  -Wno-padded
  -Wno-switch-default
  -Wno-exit-time-destructors
  -Wno-documentation-unknown-command
  -Wno-reserved-macro-identifier
  -Wfunction-effects # https://clang.llvm.org/docs/FunctionEffectAnalysis.html
  -Wperf-constraint-implies-noexcept
  -Wno-c2y-extensions
  -Wno-c23-extensions
  -Wno-poison-system-directories) 

# GCC warnings
set(GCC_WARNINGS
  -Wshadow # warn the user if a variable declaration shadows one from a parent context
  -Wcast-align # warn for potential performance problem casts
  -Wconversion # warn on type conversions that may lose data
  -Wsign-conversion # warn on sign conversions
  -Wnull-dereference # warn if a null dereference is detected
  -Wdouble-promotion # warn if float is implicitly promoted to double
  -Wformat=2 # warn on security issues around functions that format output (ie printf)
  -Wimplicit-fallthrough # warn on statements that fallthrough without an explicit annotation
  -Wduplicated-cond # warn if if / else chain has duplicated conditions
  -Wduplicated-branches # warn if if / else branches have duplicated code
  -Wlogical-op # warn about logical operations being used where bitwise were probably wanted
  -Wcast-qual
  -Wpointer-arith
)

# Target instruction set baseline. Exploit SIMD and vectorization available in recent processors
#   x86-64-v3 : AVX2, FMA, BMI2 (e.g. Intel Haswell / AMD Excavator)
#   armv8.2-a : Cortex-A55/A76 and later (e.g. Raspberry Pi 5, Jetson Orin). 
#               set armv8-a for older cores such as Raspberry Pi 4.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
  set(TARGET_ARCH_DEFAULT "x86-64-v3")
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$")
  set(TARGET_ARCH_DEFAULT "armv8.2-a")
else()
  set(TARGET_ARCH_DEFAULT "")
endif()
set(TARGET_ARCH "${TARGET_ARCH_DEFAULT}" CACHE STRING "Value passed to -march (empty: compiler default)")
if(TARGET_ARCH)
  add_compile_options(-march=${TARGET_ARCH})
endif()

option(ENABLE_HARDENING "Enable compiler and standard library hardening" OFF)

if(CMAKE_CXX_COMPILER_ID MATCHES Clang)
  add_compile_options(-fcolor-diagnostics -fexperimental-library ${CLANG_WARNINGS})
  if(ENABLE_HARDENING)
    add_compile_definitions(_LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_FAST)
  endif()
elseif(CMAKE_CXX_COMPILER_ID MATCHES GNU)
  add_compile_options(-fdiagnostics-color=always ${GCC_WARNINGS})
  if(ENABLE_HARDENING)
    add_compile_options(-fhardened)
    add_link_options(-fhardened)
  endif()
else()
  message(FATAL_ERROR "Unsupported compiler '${CMAKE_CXX_COMPILER_ID}'")
endif()

# enable sanitizer options
set(SANITIZERS "")

option(ENABLE_ASAN "Enable address sanitizer" OFF)
if(ENABLE_ASAN)
  list(APPEND SANITIZERS "address")
endif()

option(ENABLE_LSAN "Enable run-time memory leak detector" OFF)
if(ENABLE_LSAN)
  list(APPEND SANITIZERS "leak")
endif()

option(ENABLE_UBSAN "Enable undefined behavior sanitizer" OFF)
if(ENABLE_UBSAN)
  list(APPEND SANITIZERS "undefined")
endif()

option(ENABLE_TSAN "Enable thread sanitizer" OFF)
if(ENABLE_TSAN)
  if("address" IN_LIST SANITIZERS OR "leak" IN_LIST SANITIZERS)
    message(FATAL_ERROR "Thread sanitizer does not work with Address and Leak sanitizer enabled")
  else()
    list(APPEND SANITIZERS "thread")
  endif()
endif()

option(ENABLE_MSAN "Enable memory sanitizer" OFF)
if(ENABLE_MSAN)
  if(CMAKE_CXX_COMPILER_ID MATCHES Clang)
    message(WARNING "Memory sanitizer requires all code (including libc++) to be MSAN-instrumented to avoid false positives")
  endif()
  if("address" IN_LIST SANITIZERS
     OR "thread" IN_LIST SANITIZERS
     OR "leak" IN_LIST SANITIZERS)
    message(
      FATAL_ERROR "Memory sanitizer does not work with Address, Thread or Leak sanitizer enabled")
  else()
    list(APPEND SANITIZERS "memory")
  endif()
endif()

option(ENABLE_RTSAN "Enable realtime sanitizer" OFF)
if(ENABLE_RTSAN)
  if(NOT CMAKE_CXX_COMPILER_ID MATCHES Clang)
    message(FATAL_ERROR "Realtime sanitizer requires Clang")
  endif()
  if(SANITIZERS)
    message(FATAL_ERROR "Realtime sanitizer cannot be combined with other sanitizers")
  endif()
  list(APPEND SANITIZERS "realtime")
endif()

list(JOIN SANITIZERS "," LIST_OF_SANITIZERS)
if(LIST_OF_SANITIZERS)
  add_compile_options(-fsanitize=${LIST_OF_SANITIZERS} -fno-omit-frame-pointer)
  add_link_options(-fsanitize=${LIST_OF_SANITIZERS})
endif()

# Set whether to enable inter-procedural optimisation
option(ENABLE_IPO "Enable interprocedural optimization" OFF)
if(ENABLE_IPO)
  include(CheckIPOSupported)
  check_ipo_supported(RESULT is_ipo_supported OUTPUT output)
  if(is_ipo_supported)
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION ON)
  else()
    message(WARNING "Interprocedural optimisation is not supported: ${output}")
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION OFF)
  endif()
endif()

# Configure compiler cache
option(ENABLE_CACHE "Enable cache if available" ON)
if(ENABLE_CACHE)
  find_program(CACHE_BIN NAMES ccache sccache)
  if(CACHE_BIN)
    set(CMAKE_CXX_COMPILER_LAUNCHER ${CACHE_BIN})
    set(CMAKE_C_COMPILER_LAUNCHER ${CACHE_BIN})
  else()
    message(WARNING "Compiler cache requested but none found")
  endif()
endif()

# Configure test coverage
option(ENABLE_COVERAGE "Collect coverage data" OFF)
if(ENABLE_COVERAGE)
  add_compile_options("--coverage")
  add_link_options("--coverage")
endif()

# Include-what-you-use
option(ENABLE_IWYU "Enable include-what-you-use analysis" OFF)
if(ENABLE_IWYU)
  find_program(IWYU_BIN NAMES include-what-you-use iwyu QUIET)
  if(NOT IWYU_BIN)
    message(WARNING "IWYU requested but include-what-you-use was not found")
  endif()
endif()

# Linter (clang-tidy)
option(ENABLE_LINTER "Enable static analysis" ON)
option(LINTER_WARNING_IS_ERROR "Treat linter warnings as errors" OFF)
if(ENABLE_LINTER)
  find_program(LINTER_BIN NAMES clang-tidy QUIET)
  if(LINTER_BIN)
    set(LINTER_ARGS
      -extra-arg=-Wno-ignored-optimization-argument
      -extra-arg=-Wno-unknown-warning-option)
    if(LINTER_WARNING_IS_ERROR)
      list(APPEND LINTER_ARGS -warnings-as-errors=*)
    endif()  
    # NOTE: To speed up linting, clang-tidy is invoked via clang-tidy-cache.
    # (https://github.com/matus-chochlik/ctcache)
    if(NOT DEFINED ENV{CTCACHE_DIR})
      if(DEFINED ENV{XDG_CACHE_HOME} AND NOT "$ENV{XDG_CACHE_HOME}" STREQUAL "")
        set(CTCACHE_DIR_DEFAULT "$ENV{XDG_CACHE_HOME}/clang-tidy/${CMAKE_PROJECT_NAME}")
      elseif(DEFINED ENV{HOME} AND NOT "$ENV{HOME}" STREQUAL "")
        set(CTCACHE_DIR_DEFAULT "$ENV{HOME}/.cache/clang-tidy/${CMAKE_PROJECT_NAME}")
      else()
        set(CTCACHE_DIR_DEFAULT "${CMAKE_SOURCE_DIR}/.cache/clang-tidy")
      endif()
    else()
      set(CTCACHE_DIR_DEFAULT "$ENV{CTCACHE_DIR}")
    endif()
    set(LINTER_INVOKE_COMMAND
      ${CMAKE_COMMAND} -E env
        "CTCACHE_DIR=${CTCACHE_DIR_DEFAULT}"
        CTCACHE_STRIP_SRC=1
        "CTCACHE_STRIP=${CMAKE_SOURCE_DIR}:${CMAKE_BINARY_DIR}"
        ${GBS_TEMPLATES_DIR}/clang-tidy-cache.py ${LINTER_BIN} -p ${CMAKE_BINARY_DIR} ${LINTER_ARGS})
    set(CMAKE_C_CLANG_TIDY ${LINTER_INVOKE_COMMAND})
    set(CMAKE_CXX_CLANG_TIDY ${LINTER_INVOKE_COMMAND})
  else()
    message(WARNING "Linter (clang-tidy) not found.")
  endif()
endif()

# print summary
message(STATUS "Compiler configuration:")
message(STATUS "\tCompiler          : ${CMAKE_CXX_COMPILER_ID}-${CMAKE_CXX_COMPILER_VERSION}")
message(STATUS "\tBUILD_SHARED_LIBS : ${BUILD_SHARED_LIBS}")
message(STATUS "\tTARGET_ARCH       : ${TARGET_ARCH}")
message(STATUS "\tENABLE_CACHE      : ${ENABLE_CACHE} (${CACHE_BIN})")
message(STATUS "\tENABLE_IPO        : ${ENABLE_IPO} (supported: ${is_ipo_supported})")
message(STATUS "\tENABLE_HARDENING  : ${ENABLE_HARDENING}")
message(STATUS "\tENABLE_ASAN       : ${ENABLE_ASAN}")
message(STATUS "\tENABLE_LSAN       : ${ENABLE_LSAN}")
message(STATUS "\tENABLE_MSAN       : ${ENABLE_MSAN}")
message(STATUS "\tENABLE_RTSAN      : ${ENABLE_RTSAN}")
message(STATUS "\tENABLE_TSAN       : ${ENABLE_TSAN}")
message(STATUS "\tENABLE_UBSAN      : ${ENABLE_UBSAN}")
message(STATUS "\tENABLE_COVERAGE   : ${ENABLE_COVERAGE}")
message(STATUS "\tENABLE_IWYU       : ${ENABLE_IWYU} (${IWYU_BIN})")
message(STATUS "\tENABLE_LINTER           : ${ENABLE_LINTER} (${LINTER_BIN})")
message(STATUS "\tLINTER_WARNING_IS_ERROR : ${LINTER_WARNING_IS_ERROR}")
