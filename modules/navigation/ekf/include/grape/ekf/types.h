//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include "grape/linalg/frames.h"
#include "grape/nav_interface/so3.h"
#include "grape/nav_interface/types.h"

namespace grape::ekf {

/// The estimator works in the frames, samples and rotations it shares with sensor drivers
using namespace nav_interface;

/// Phase centre of the GNSS antenna that reports position and velocity
struct PrimaryAntenna : linalg::PointTag {};

/// Phase centre of the second antenna of a dual-antenna (moving baseline) GNSS heading receiver
struct SecondaryAntenna : linalg::PointTag {};

}  // namespace grape::ekf
