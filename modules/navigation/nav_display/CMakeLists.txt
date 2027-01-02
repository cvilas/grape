# =================================================================================================
# Copyright (C) 2027 GRAPE Contributors
# =================================================================================================

declare_module(
  NAME nav_display
  DEPENDS_ON_MODULES "base;conio;font;nav_interface"
  DEPENDS_ON_EXTERNAL_PROJECTS "SDL3;SDL3_ttf")

find_package(SDL3 ${SDL3_VERSION_REQUIRED} REQUIRED)
find_package(SDL3_ttf ${SDL3_TTF_VERSION_REQUIRED} REQUIRED)

add_subdirectory(apps)
add_subdirectory(tests)
