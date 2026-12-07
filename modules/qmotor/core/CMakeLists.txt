# =================================================================================================
# Copyright (C) 2026 GRAPE Contributors
# =================================================================================================

declare_module(
  NAME qmotor_core
  DEPENDS_ON_MODULES "probe_controller;script"
  DEPENDS_ON_EXTERNAL_PROJECTS "")

define_module_library(
  NAME qmotor_core
  PUBLIC_LINK_LIBS "grape::probe_controller;grape::script"
  SOURCES src/control_program.cpp
  PUBLIC_HEADERS include/grape/qmotor/control_program.h)

add_subdirectory(tests)
add_subdirectory(examples)
