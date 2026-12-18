# =================================================================================================
# Copyright (C) 2026 GRAPE Contributors
# =================================================================================================

define_module_app(
  NAME ekf_node
  SOURCES ekf_node.cpp
  PUBLIC_LINK_LIBS "grape::conio;grape::realtime")
