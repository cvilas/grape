# =================================================================================================
# Copyright (C) 2027 GRAPE Contributors
# =================================================================================================

define_module_app(
  NAME sense_hat_nav_driver
  SOURCES sense_hat_nav_driver.cpp compass.h conversions.h hard_iron.h nav_display.h
  PUBLIC_LINK_LIBS "grape::conio;grape::nav_interface;grape::realtime")
