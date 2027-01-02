# =================================================================================================
# Copyright (C) 2027 GRAPE Contributors
# =================================================================================================

declare_module(
  NAME font
  DEPENDS_ON_MODULES ""
  DEPENDS_ON_EXTERNAL_PROJECTS "")

define_module_library(
  NAME font
  SOURCES src/roboto_mono.cpp
  PUBLIC_HEADERS include/grape/font/roboto_mono.h)
