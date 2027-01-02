# =================================================================================================
# Copyright (C) 2027 GRAPE Contributors
# =================================================================================================

define_module_app(
  NAME nav_sub
  SOURCES nav_sub.cpp ../estimate_topic.h
  PUBLIC_LINK_LIBS "grape::conio;grape::ipc;grape::nav_interface")
