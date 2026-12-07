# =================================================================================================
# Copyright (C) 2026 GRAPE Contributors
# =================================================================================================

declare_module(
  NAME qmotor_apps
  DEPENDS_ON_MODULES "base;ipc;plot;probe_controller;qmotor_core;realtime;script;serdes"
  DEPENDS_ON_EXTERNAL_PROJECTS "SDL3;imgui")

find_package(SDL3 ${SDL3_VERSION_REQUIRED} REQUIRED)
find_package(imgui ${IMGUI_VERSION_REQUIRED} EXACT REQUIRED CONFIG)

define_module_app(
  NAME sine_controller
  SOURCES sine_controller.cpp
  PUBLIC_LINK_LIBS
    "grape::base;grape::ipc;grape::probe_controller;grape::qmotor_core;grape::realtime;grape::script;grape::serdes")

define_module_app(
  NAME monitor
  SOURCES monitor.cpp
  PUBLIC_LINK_LIBS
    "grape::base;grape::ipc;grape::plot;grape::probe_controller;grape::script;grape::serdes;SDL3::SDL3;imgui::sdl3;imgui::sdlrenderer3")

add_subdirectory(tests)
