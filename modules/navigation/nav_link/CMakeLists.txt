# =================================================================================================
# Copyright (C) 2027 GRAPE Contributors
# =================================================================================================

declare_module(
  NAME nav_link
  DEPENDS_ON_MODULES "base;conio;ipc;linalg;nav_interface;serdes"
  DEPENDS_ON_EXTERNAL_PROJECTS "")

add_subdirectory(apps)
add_subdirectory(tests)
