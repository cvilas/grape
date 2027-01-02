# =================================================================================================
# Copyright (C) 2027 GRAPE Contributors
# =================================================================================================

define_module_app(
  NAME nav_pub
  SOURCES nav_pub.cpp ../estimate_topic.h
  PUBLIC_LINK_LIBS "grape::conio;grape::ipc;grape::nav_interface")
