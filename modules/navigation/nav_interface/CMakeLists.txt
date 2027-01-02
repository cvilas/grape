# =================================================================================================
# Copyright (C) 2027 GRAPE Contributors
# =================================================================================================

declare_module(
  NAME nav_interface
  DEPENDS_ON_MODULES "base;linalg;realtime"
  DEPENDS_ON_EXTERNAL_PROJECTS "")

define_module_library(
  NAME nav_interface
  PUBLIC_HEADERS
    include/grape/nav_interface/atmosphere.h include/grape/nav_interface/estimate_monitor.h
    include/grape/nav_interface/rings.h include/grape/nav_interface/so3.h
    include/grape/nav_interface/types.h
  PUBLIC_LINK_LIBS "grape::base;grape::linalg;grape::realtime")

add_subdirectory(tests)
