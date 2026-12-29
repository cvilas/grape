//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/clock/clock_broadcaster.h"

#include <cerrno>
#include <climits>
#include <cstdint>
#include <format>
#include <limits>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include <linux/futex.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "grape/exception.h"
#include "tick.h"

namespace grape::clock {

namespace {

//-------------------------------------------------------------------------------------------------
void wakeAll(Tick::Pulse& pulse) {
  pulse.wakes.fetch_add(1);
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
  if (syscall(SYS_futex, &pulse.wakes, FUTEX_WAKE, INT_MAX, nullptr, nullptr, 0) == -1) {
    panic<Exception>("(futex_wake) " + std::system_category().message(errno));
  }
}

//-------------------------------------------------------------------------------------------------
// Remove the region and end all waits on it
void stop(SharedMemory& shm) {
  const auto unlinked = shm.unlink();
  auto& pulse = Tick::in(shm).pulse;
  pulse.state.store(Tick::State::Ended);
  wakeAll(pulse);
  if (not unlinked) {
    panic<Exception>(std::string(unlinked.error().message()));
  }
}

//-------------------------------------------------------------------------------------------------
// Throws if another broadcaster is running
auto claim(std::string_view id) -> SharedMemory {
  for (;;) {
    auto shm = SharedMemory::own(Tick::shmName(id), sizeof(Tick));
    if (not shm) {
      panic<Exception>(std::format("Clock broadcaster '{}': {}", id, shm.error().message()));
    }
    auto expected = Tick::State::Unclaimed;
    if ((shm->data().size() == sizeof(Tick)) and
        Tick::in(*shm).pulse.state.compare_exchange_strong(expected, Tick::State::Claimed)) {
      return std::move(*shm);
    }
    // Left by a broadcaster that crashed, or an older version. Replace it. If smaller than Tick,
    // stop() is still safe, as memory is mapped in whole pages
    stop(*shm);
  }
}

}  // namespace

//-------------------------------------------------------------------------------------------------
struct ClockBroadcaster::Impl {
  SharedMemory shm;
};

//-------------------------------------------------------------------------------------------------
ClockBroadcaster::ClockBroadcaster(Config config)
  : config_(std::move(config)), impl_(std::make_unique<Impl>(claim(config_.name))) {
}

//-------------------------------------------------------------------------------------------------
ClockBroadcaster::~ClockBroadcaster() {
  try {
    stop(impl_->shm);
  } catch (...) {
    grape::Exception::print();
  }
}

//-------------------------------------------------------------------------------------------------
void ClockBroadcaster::post(const FollowerClock::TimePoint& tp) {
  static constexpr auto NO_TICK = std::numeric_limits<std::int64_t>::max();
  const auto nanos = FollowerClock::toNanos(tp);
  auto& tick = Tick::in(impl_->shm);
  tick.pulse.nanos.store(nanos);
  if (tick.wake_at.load() <= nanos) {
    // Clear before waking, as followers not yet due will set it again
    tick.wake_at.store(NO_TICK);
    wakeAll(tick.pulse);
  }
}

}  // namespace grape::clock
