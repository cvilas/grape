//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <algorithm>
#include <chrono>

#include "grape/wall_clock.h"

namespace grape::camera {

//=================================================================================================
/// Estimates the wall clock time of frame capture from driver timestamps
///
/// Driver timestamps are precise, but have a constant unknown offset from the steady clock. Frames
/// take varying time to reach us, so the one that took the least gives the best estimate of offset.
/// The estimate improves over the first few frames, and is late by that least delay.
class CaptureClock {
public:
  using Nanos = std::chrono::nanoseconds;

  /// @param frame_time Driver timestamp of the frame
  /// @param steady_now Time now on the steady clock
  /// @param wall_now Time now on the wall clock
  /// @return Wall clock time of frame capture
  [[nodiscard]] constexpr auto toWallTime(Nanos frame_time, Nanos steady_now,
                                          WallClock::TimePoint wall_now) -> WallClock::TimePoint {
    const auto age = steady_now - frame_time;
    min_age_ = std::min(min_age_, age);
    return wall_now - (age - min_age_);
  }

private:
  Nanos min_age_{ Nanos::max() };
};

}  // namespace grape::camera
