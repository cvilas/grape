# =================================================================================================
# Copyright (C) 2023 GRAPE Contributors
# =================================================================================================

define_module_app(
  NAME run_rt
  SOURCES run_rt.cpp
  PUBLIC_LINK_LIBS grape::conio)

# Lets run_rt set real-time priority without being run as root
set_target_properties(grape_run_rt PROPERTIES INSTALL_FILE_CAPABILITIES "cap_sys_nice=ep")
