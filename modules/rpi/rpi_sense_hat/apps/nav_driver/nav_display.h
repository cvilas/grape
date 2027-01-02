//=================================================================================================
// Copyright (C) 2027 GRAPE Contributors
//=================================================================================================

#pragma once

#include <chrono>

#include "compass.h"
#include "grape/nav_interface/estimate_monitor.h"
#include "grape/rpi/sense_hat/display.h"

namespace grape::rpi::sense_hat {

//=================================================================================================
/// Shows the state estimator's attitude on the LED matrix (see compass.h). Dark while there is no
/// recent estimate: the estimator may start, stop and restart at any time.
class NavDisplay {
public:
  NavDisplay() {
    display_.clear();
  }

  ~NavDisplay() {
    display_.clear();
  }

  NavDisplay(const NavDisplay&) = delete;
  NavDisplay(NavDisplay&&) = delete;
  auto operator=(const NavDisplay&) = delete;
  auto operator=(NavDisplay&&) = delete;

  /// Redraws if due. Call at least as often as REFRESH_INTERVAL, not from a real-time thread.
  void update() {
    const auto now = Clock::now();
    if (now < next_refresh_) {
      return;
    }
    next_refresh_ = now + REFRESH_INTERVAL;
    const auto estimate = monitor_.latest();
    const auto frame = estimate ? drawCompass(*estimate) : Frame{};
    if (frame != shown_) {
      display_.set(frame);
      shown_ = frame;
    }
  }

private:
  using Clock = std::chrono::steady_clock;

  /// Every redraw occupies the i2c bus for several milliseconds, which delays IMU reads. So redraw
  /// no more often than this, and only if the picture changed.
  static constexpr auto REFRESH_INTERVAL = std::chrono::milliseconds{ 200 };

  Display display_;
  nav_interface::EstimateMonitor monitor_;
  Frame shown_{};
  Clock::time_point next_refresh_;
};

}  // namespace grape::rpi::sense_hat
