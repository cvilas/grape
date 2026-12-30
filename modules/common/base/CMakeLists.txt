# =================================================================================================
# Copyright (C) 2023 GRAPE Contributors
# =================================================================================================

declare_module(NAME base NO_MODULE_DEPENDENCIES)

set(HEADERS
    include/grape/compiler_attributes.h
    include/grape/cpu.h
    include/grape/error.h
    include/grape/exception.h
    include/grape/fixed_string.h
    include/grape/mpscq.h
    include/grape/scope_guard.h
    include/grape/shared_memory.h
    include/grape/stacktrace.h
    include/grape/type_name.h
    include/grape/wall_clock.h
    include/grape/wall_timer.h)

set(SOURCES src/exception.cpp src/shared_memory.cpp src/stacktrace.cpp)

define_module_library(
  NAME base
  SOURCES ${SOURCES}
  PUBLIC_HEADERS ${HEADERS})

add_subdirectory(examples)
add_subdirectory(tests)
