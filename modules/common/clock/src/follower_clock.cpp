//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/clock/follower_clock.h"

#include <compare>
#include <tuple>

#include "grape/shared_memory.h"
#include "tick.h"

namespace grape::clock {

//-------------------------------------------------------------------------------------------------
struct FollowerClock::Impl : ShmTick {
  using ShmTick::ShmTick;
};

//-------------------------------------------------------------------------------------------------
FollowerClock::~FollowerClock() = default;

//-------------------------------------------------------------------------------------------------
FollowerClock::FollowerClock(std::string_view source_name)
  : impl_(std::make_unique<Impl>(ShmTick::init(source_name))) {
}

//-------------------------------------------------------------------------------------------------
auto FollowerClock::waitForNextTick(std::chrono::milliseconds timeout) const -> bool {
  return impl_->tick().waitForNext(timeout);
}

//-------------------------------------------------------------------------------------------------
auto FollowerClock::now() const noexcept -> FollowerClock::TimePoint {
  return FollowerClock::fromNanos(impl_->tick().get());
}

//-------------------------------------------------------------------------------------------------
void FollowerClock::sleepUntil(const FollowerClock::TimePoint& tp) const {
  // give up if the broadcaster stops ticking for this long
  static constexpr auto STALL_TIMEOUT = std::chrono::milliseconds(500);
  std::ignore = impl_->tick().waitUntil(FollowerClock::toNanos(tp), STALL_TIMEOUT);
}

//-------------------------------------------------------------------------------------------------
void FollowerClock::sleepFor(const FollowerClock::Duration& dt) const {
  sleepUntil(now() + dt);
}

}  // namespace grape::clock
