# =================================================================================================
# Copyright (C) 2026 GRAPE Contributors
# =================================================================================================

declare_module(
  NAME ekf
  DEPENDS_ON_MODULES "base;linalg;utils"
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
    include/grape/ekf/so3.h
    include/grape/ekf/state.h
    include/grape/ekf/time_buffer.h
    include/grape/ekf/types.h)
set(SOURCES
    src/config.cpp
    src/estimator.cpp
    src/geodesy.cpp
    src/height_bias_estimator.cpp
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
  PUBLIC_LINK_LIBS "grape::base;grape::linalg;grape::utils")

add_subdirectory(examples)
add_subdirectory(tests)
