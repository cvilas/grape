//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>

#include "grape/shared_memory.h"

namespace grape::clock {

//=================================================================================================
// Contents of the shared memory. All zeros is a valid initial state
//
// A follower lowers wake_at to the time it waits for, then sleeps on the futex word wakes. The
// tick that reaches wake_at resets it and wakes all followers; those not yet due repeat. Other
// ticks make no system call.
//
// No wake is lost, because of the order of (sequentially consistent) operations:
// - follower: read wakes, lower wake_at, check time and state, sleep if wakes is unchanged
// - broadcaster: set time, reset wake_at if reached, change wakes, wake
struct Tick {
  enum class State : std::uint8_t { Unclaimed, Claimed, Ended };

  // Written by the broadcaster only
  struct Pulse {
    std::atomic<std::int64_t> nanos;
    std::atomic<std::uint32_t> wakes;  //!< futex word
    std::atomic<State> state;
  };

  static constexpr auto MAX_PAGE_SIZE = 65536U;

  Pulse pulse;
  // Keeps wake_at off the pages of pulse, which are read-only to followers
  std::array<std::byte, MAX_PAGE_SIZE - sizeof(Pulse)> padding;
  std::atomic<std::int64_t> wake_at;  //!< lowered by followers, reset by the broadcaster

  static auto in(const SharedMemory& shm) -> Tick& {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return *reinterpret_cast<Tick*>(shm.data().data());
  }

  static auto shmName(std::string_view id) -> std::string {
    return std::format("/{}_tick", id);
  }
};

}  // namespace grape::clock
