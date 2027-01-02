# =================================================================================================
# Copyright (C) 2026 GRAPE Contributors
# =================================================================================================

declare_module(
  NAME ekf
  DEPENDS_ON_MODULES "base;conio;linalg;nav_interface;realtime;script;utils"
  DEPENDS_ON_EXTERNAL_PROJECTS "")

set(HEADERS
    include/grape/ekf/config.h
    include/grape/ekf/estimator.h
    include/grape/ekf/geodesy.h
    include/grape/ekf/height_bias_estimator.h
    include/grape/ekf/imu_down_sampler.h
    include/grape/ekf/kalman_update.h
    include/grape/ekf/observation_models.h
    include/grape/ekf/propagation.h
    include/grape/ekf/simulation.h
    include/grape/ekf/state.h
    include/grape/ekf/time_buffer.h
    include/grape/ekf/types.h)
set(SOURCES
    src/config.cpp
    src/estimator.cpp
    src/geodesy.cpp
    src/imu_down_sampler.cpp
    src/kalman_update.cpp
    src/observation_models.cpp
    src/propagation.cpp
    src/simulation.cpp
    src/state.cpp)

define_module_library(
  NAME ekf
  SOURCES ${SOURCES}
  PUBLIC_HEADERS ${HEADERS}
  PUBLIC_LINK_LIBS "grape::base;grape::linalg;grape::nav_interface;grape::script;grape::utils")

# Configurations: ekf.lua for the example's simulated vehicle, and a template for real ones;
# sense_hat.lua for the Raspberry Pi Sense HAT. Deployed where grape::utils::resolveFilePath() finds
# them as "ekf/<name>.lua".
set(CONF_DEST_DIR ${CMAKE_PROJECT_NAME}/ekf)
configure_file(config/ekf.lua ${CMAKE_BINARY_DIR}/share/${CONF_DEST_DIR}/ekf.lua COPYONLY)
configure_file(config/sense_hat.lua ${CMAKE_BINARY_DIR}/share/${CONF_DEST_DIR}/sense_hat.lua
               COPYONLY)
install(
  FILES config/ekf.lua config/sense_hat.lua
  DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/${CONF_DEST_DIR}
  COMPONENT runtime)

add_subdirectory(apps)
add_subdirectory(examples)
add_subdirectory(tests)
