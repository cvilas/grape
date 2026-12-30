# =================================================================================================
# Copyright (C) 2025 GRAPE Contributors
# =================================================================================================

define_module_app(
  NAME camera_sub
  SOURCES camera_sub.cpp
  PUBLIC_LINK_LIBS "grape::conio;grape::ipc;SDL3::SDL3")
