# =================================================================================================
# Copyright (C) 2027 GRAPE Contributors
# =================================================================================================

define_module_app(
  NAME nav_hud
  SOURCES nav_hud.cpp
          drawing.cpp
          drawing.h
          symbology.cpp
          symbology.h
          window.cpp
          window.h
  PUBLIC_LINK_LIBS "grape::conio;grape::font;grape::nav_interface;SDL3::SDL3;SDL3_ttf::SDL3_ttf")
