//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/clock/follower_clock.h"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <expected>
#include <format>
#include <limits>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>

#include <linux/futex.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "grape/error.h"
#include "grape/exception.h"
#include "tick.h"

namespace grape::clock {

namespace {

constexpr auto ENDED_MSG = "Clock broadcaster stopped or crashed";

//-------------------------------------------------------------------------------------------------
// Creates the region if the broadcaster hasn't started
auto follow(std::string_view id) -> SharedMemory {
  // Retry, as another process may be between creating the region and setting its size
  static constexpr auto MAX_ATTEMPTS = 100;
  static constexpr auto RETRY_PERIOD = std::chrono::milliseconds(1);
  static constexpr auto ACCESS = SharedMemory::Access::ReadWrite;
  const auto name = Tick::shmName(id);
  for (auto attempt = 1;; ++attempt) {
    auto created = SharedMemory::create(name, sizeof(Tick), ACCESS);
    if (created) {
      return std::move(*created);
    }
    auto opened = SharedMemory::open(name, ACCESS);
    if (opened and (opened->data().size() == sizeof(Tick))) {
      return std::move(*opened);
    }
    if (attempt == MAX_ATTEMPTS) {
      panic<Exception>(std::format("Shm create: '{}'; open: '{}'", created.error().message(),
                                   opened ? "unexpected size" : opened.error().message()));
    }
    std::this_thread::sleep_for(RETRY_PERIOD);
  }
}

}  // namespace

//-------------------------------------------------------------------------------------------------
struct FollowerClock::Impl {
  explicit Impl(std::string_view id) : shm(follow(id)) {
    // Only the broadcaster may change the time
    if (::mprotect(shm.data().data(), sizeof(Tick::Pulse), PROT_READ) != 0) {
      panic<Exception>("(mprotect) " + std::system_category().message(errno));
    }
  }

  [[nodiscard]] auto pulse() const -> const Tick::Pulse& {
    return Tick::in(shm).pulse;
  }

  void requestWake(std::int64_t nanos) const {
    auto& wake_at = Tick::in(shm).wake_at;
    auto current = wake_at.load();
    while ((nanos < current) and not wake_at.compare_exchange_weak(current, nanos)) {
    }
  }

  // Sleep while wakes equals seen
  // @return false on timeout, else true. Error on signal, or if the broadcaster crashed
  [[nodiscard]] auto sleep(std::uint32_t seen, std::chrono::milliseconds timeout) const
      -> std::expected<bool, Error> {
    const auto sec = std::chrono::floor<std::chrono::seconds>(timeout);
    const auto nsec = std::chrono::nanoseconds(timeout - sec);
    const auto ts = timespec{ .tv_sec = sec.count(), .tv_nsec = nsec.count() };
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
    if (syscall(SYS_futex, &pulse().wakes, FUTEX_WAIT, seen, &ts, nullptr, 0) == 0) {
      return true;
    }
    switch (const auto err = errno; err) {
      case EAGAIN:  // wakes had already changed
        return true;
      case ETIMEDOUT:
        if ((pulse().state.load() != Tick::State::Unclaimed) and not shm.isLocked()) {
          return std::unexpected(Error{ ENDED_MSG });
        }
        return false;
      case EINTR:
        return std::unexpected(Error{ "Interrupted by a signal" });
      default:
        panic<Exception>("(futex_wait) " + std::system_category().message(err));
    }
  }

  SharedMemory shm;  //!< locked by a live broadcaster
};

//-------------------------------------------------------------------------------------------------
FollowerClock::~FollowerClock() = default;

//-------------------------------------------------------------------------------------------------
FollowerClock::FollowerClock(std::string_view source_name)
  : impl_(std::make_unique<Impl>(source_name)) {
}

//-------------------------------------------------------------------------------------------------
auto FollowerClock::waitForNextTick(std::chrono::milliseconds timeout) const
    -> std::expected<void, Error> {
  static constexpr auto ANY_TICK = std::numeric_limits<std::int64_t>::min();
  const auto& pulse = impl_->pulse();
  const auto seen = pulse.wakes.load();
  impl_->requestWake(ANY_TICK);
  for (;;) {
    if (pulse.state.load() == Tick::State::Ended) {
      return std::unexpected(Error{ ENDED_MSG });
    }
    if (pulse.wakes.load() != seen) {
      return {};
    }
    const auto woken = impl_->sleep(seen, timeout);
    if (not woken) {
      return std::unexpected(woken.error());
    }
    if (not *woken) {
      return std::unexpected(Error{ "Timed out" });
    }
  }
}

//-------------------------------------------------------------------------------------------------
auto FollowerClock::now() const noexcept -> FollowerClock::TimePoint {
  return FollowerClock::fromNanos(impl_->pulse().nanos.load(std::memory_order_relaxed));
}

//-------------------------------------------------------------------------------------------------
auto FollowerClock::sleepUntil(const FollowerClock::TimePoint& tp) const
    -> std::expected<void, Error> {
  // Without a timeout, the kernel resumes the sleep after a signal if its handler is SA_RESTART
  static constexpr auto CRASH_CHECK_PERIOD = std::chrono::seconds(1);
  const auto deadline = FollowerClock::toNanos(tp);
  const auto& pulse = impl_->pulse();
  for (;;) {
    const auto seen = pulse.wakes.load();
    impl_->requestWake(deadline);
    if (pulse.state.load() == Tick::State::Ended) {
      return std::unexpected(Error{ ENDED_MSG });
    }
    if (pulse.nanos.load() >= deadline) {
      return {};
    }
    if (const auto woken = impl_->sleep(seen, CRASH_CHECK_PERIOD); not woken) {
      return std::unexpected(woken.error());
    }
  }
}

//-------------------------------------------------------------------------------------------------
auto FollowerClock::sleepFor(const FollowerClock::Duration& dt) const
    -> std::expected<void, Error> {
  return sleepUntil(now() + dt);
}

}  // namespace grape::clock
