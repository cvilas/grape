# =================================================================================================
# Copyright (C) 2027 GRAPE Contributors
# =================================================================================================

set(HUD_DIR ${MODULE_SOURCE_DIR}/apps/hud)

define_module_test(
  NAME tests
  SOURCES drawing_tests.cpp symbology_tests.cpp ${HUD_DIR}/drawing.cpp ${HUD_DIR}/symbology.cpp
  PRIVATE_INCLUDE_PATHS ${HUD_DIR}
  PRIVATE_LINK_LIBS "grape::font;grape::nav_interface")
