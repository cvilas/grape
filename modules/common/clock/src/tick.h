//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <array>
#include <atomic>
#include <bit>
#include <cerrno>
#include <chrono>
#include <climits>
#include <cstdint>
#include <ctime>
#include <format>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>

#include <linux/futex.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "grape/exception.h"
#include "grape/shared_memory.h"
#include "grape/utils/scope_guard.h"

namespace grape::clock {

//=================================================================================================
// Timing pulse transmitted from broadcaster to followers, in shared memory
//
// Followers sleep on a futex. To keep post() cheap, the broadcaster makes the futex system call
// only when a follower needs waking:
// - A follower waiting for the next tick counts itself in any_tick_waiters_.
// - A follower sleeping until a deadline claims a slot in deadlines_, and is woken only by the tick
//   that reaches its deadline. Each slot has its own futex bitset bit, so other sleepers stay
//   asleep. When every slot is taken, it wakes on every tick instead.
// A follower registers before it reads count_, and post() changes count_ before it looks for
// registrations. With sequentially consistent operations, either post() sees the follower, or the
// follower sees the new count and doesn't sleep.
//
// A follower that dies while registered leaves its registration behind until the broadcaster
// recreates the shared memory: its slot stays taken, and a leftover any_tick_waiters_ count makes
// every post() call futex wake.
//
// Shared memory starts zeroed, which is a valid initial state.
class Tick {
public:
  /// @return time of the latest tick, in nanoseconds
  [[nodiscard]] auto get() const -> std::int64_t;

  /// Publish a tick, waking the followers that are waiting for it
  /// @param nanos time of the tick, in nanoseconds
  void post(std::int64_t nanos);

  /// Wait for the next tick
  /// @param timeout How long to wait
  /// @return true if a tick arrived, false if none arrived within timeout
  [[nodiscard]] auto waitForNext(std::chrono::milliseconds timeout) -> bool;

  /// Wait for a tick at or after a deadline
  /// @param deadline time to wait for, in nanoseconds
  /// @param stall_timeout How long ticks may stop arriving before giving up. A follower holding a
  /// slot isn't woken by ticks before its deadline, so it may notice only after twice this long
  /// @return true if the deadline was reached, false if ticks stopped arriving first
  [[nodiscard]] auto waitUntil(std::int64_t deadline, std::chrono::milliseconds stall_timeout)
      -> bool;

private:
  static constexpr auto CACHE_LINE = 128U;  // Apple M-series lines; x86 fetches line pairs
  static constexpr auto NUM_SLOTS = 31U;    // futex bitset bits 0 to 30
  static constexpr auto ANY_TICK_BIT = 1U << NUM_SLOTS;  // futex bitset bit 31
  static constexpr auto UNUSED = std::numeric_limits<std::int64_t>::max();

  [[nodiscard]] auto claimSlot() -> std::optional<unsigned>;
  void releaseSlot(unsigned slot);

  // Sleep while count_ equals seen. @return false if until passed first
  [[nodiscard]] auto sleep(std::uint32_t seen, std::uint32_t bits,
                           std::chrono::steady_clock::time_point until) -> bool;

  // Written by the broadcaster, read by followers
  alignas(CACHE_LINE) std::atomic<std::int64_t> nanos_{ 0 };
  std::atomic<std::uint32_t> count_{ 0 };  //!< futex word: changes with every tick

  // Written by followers, read by the broadcaster
  alignas(CACHE_LINE) std::atomic<std::uint32_t> any_tick_waiters_{ 0 };
  std::atomic<std::uint32_t> claimed_slots_{ 0 };  //!< bit n set while deadlines_[n] is in use
  std::array<std::atomic<std::int64_t>, NUM_SLOTS> deadlines_{};
};

//=================================================================================================
// SharedMemory region containing a single Tick
struct ShmTick : SharedMemory {
  explicit ShmTick(SharedMemory shm) : SharedMemory(std::move(shm)) {
  }

  static constexpr auto TICK_SIZE = sizeof(Tick);

  static auto shmName(std::string_view id) -> std::string {
    static constexpr std::string_view TICK_SHM_NAME_SUFFIX = "_tick";
    return std::format("/{}{}", id, TICK_SHM_NAME_SUFFIX);
  }

  static auto init(std::string_view id) -> SharedMemory {
    // Create, or else open the one another process created. Its creator sizes it just after
    // creating it, so retry briefly. A region of another size is from an incompatible version
    const auto shm_name = shmName(id);
    static constexpr auto ACCESS = SharedMemory::Access::ReadWrite;
    auto maybe_shm = SharedMemory::create(shm_name, TICK_SIZE, ACCESS);
    if (maybe_shm) {
      return std::move(maybe_shm.value());
    }

    const auto create_msg = std::string{ maybe_shm.error().message() };
    static constexpr auto INIT_TIMEOUT = std::chrono::milliseconds(100);
    static constexpr auto RETRY_PERIOD = std::chrono::milliseconds(1);
    const auto give_up = std::chrono::steady_clock::now() + INIT_TIMEOUT;
    for (;;) {
      maybe_shm = SharedMemory::open(shm_name, ACCESS);
      if (maybe_shm and (maybe_shm->data().size() == TICK_SIZE)) {
        return std::move(maybe_shm.value());
      }
      if (std::chrono::steady_clock::now() >= give_up) {
        const auto open_msg =
            maybe_shm ? std::format("{} bytes, expected {}", maybe_shm->data().size(), TICK_SIZE) :
                        std::string{ maybe_shm.error().message() };
        panic<Exception>(std::format("Shm create: '{}'; open: '{}'", create_msg, open_msg));
      }
      std::this_thread::sleep_for(RETRY_PERIOD);
    }
  }

  static void cleanup(std::string_view id) {
    std::ignore = SharedMemory::remove(shmName(id));
  }

  auto tick() -> Tick& {
    // mmap returns page-aligned memory, which satisfies Tick's cache line alignment
    static constexpr auto MIN_PAGE_SIZE = 4096U;
    static_assert(alignof(Tick) <= MIN_PAGE_SIZE);
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return *reinterpret_cast<Tick*>(data().data());
  }
};

//-------------------------------------------------------------------------------------------------
inline auto Tick::get() const -> std::int64_t {
  // Relaxed: the time is the only data. Code that needs ordering reads count_ first
  return nanos_.load(std::memory_order_relaxed);
}

//-------------------------------------------------------------------------------------------------
inline void Tick::post(std::int64_t nanos) {
  const auto prev = nanos_.load(std::memory_order_relaxed);  // the broadcaster is the only writer
  nanos_.store(nanos, std::memory_order_relaxed);  // published by the release in fetch_add
  count_.fetch_add(1, std::memory_order_seq_cst);

  // Wake only the followers waiting for this tick. A slot is woken only by the tick that reaches
  // its deadline, so a sleeper that died costs one futile wake, not one every tick
  auto wake_bits = (any_tick_waiters_.load(std::memory_order_seq_cst) > 0) ? ANY_TICK_BIT : 0U;
  auto claimed = claimed_slots_.load(std::memory_order_seq_cst);
  while (claimed != 0) {
    const auto slot = static_cast<unsigned>(std::countr_zero(claimed));
    const auto deadline = deadlines_.at(slot).load(std::memory_order_seq_cst);
    if ((prev < deadline) and (deadline <= nanos)) {
      wake_bits |= (1U << slot);
    }
    claimed &= claimed - 1;  // clear lowest set bit
  }
  if (wake_bits == 0) {
    return;
  }

  // NOLINTBEGIN(cppcoreguidelines-pro-type-vararg)
  const auto result =
      syscall(SYS_futex, &count_, FUTEX_WAKE_BITSET, INT_MAX, nullptr, nullptr, wake_bits);
  // NOLINTEND(cppcoreguidelines-pro-type-vararg)
  if (result == -1) {
    const auto err = std::error_code(errno, std::system_category());
    panic<Exception>("(futex_wake) " + err.message());  // EINVAL possible but improbable
  }
}

//-------------------------------------------------------------------------------------------------
inline auto Tick::waitForNext(std::chrono::milliseconds timeout) -> bool {
  const auto until = std::chrono::steady_clock::now() + timeout;
  any_tick_waiters_.fetch_add(1, std::memory_order_seq_cst);
  const auto seen = count_.load(std::memory_order_seq_cst);
  while ((count_.load(std::memory_order_seq_cst) == seen) and sleep(seen, ANY_TICK_BIT, until)) {
  }
  any_tick_waiters_.fetch_sub(1, std::memory_order_seq_cst);
  return count_.load(std::memory_order_seq_cst) != seen;
}

//-------------------------------------------------------------------------------------------------
inline auto Tick::waitUntil(std::int64_t deadline, std::chrono::milliseconds stall_timeout)
    -> bool {
  if (get() >= deadline) {
    return true;
  }

  // register for a wake at the deadline, or failing that, at every tick
  const auto slot = claimSlot();
  if (slot) {
    deadlines_.at(*slot).store(deadline, std::memory_order_seq_cst);
  } else {
    any_tick_waiters_.fetch_add(1, std::memory_order_seq_cst);
  }
  const auto unregister = ScopeGuard{ [this, slot] {
    if (slot) {
      releaseSlot(*slot);
    } else {
      any_tick_waiters_.fetch_sub(1, std::memory_order_seq_cst);
    }
  } };
  const auto bits = slot ? (1U << *slot) : ANY_TICK_BIT;

  // the stall timer restarts only when ticks arrive, not on signals or spurious wakes
  auto seen = count_.load(std::memory_order_seq_cst);
  auto until = std::chrono::steady_clock::now() + stall_timeout;
  while (get() < deadline) {
    const auto timed_out = not sleep(seen, bits, until);
    const auto count = count_.load(std::memory_order_seq_cst);
    if (count != seen) {
      seen = count;
      until = std::chrono::steady_clock::now() + stall_timeout;
    } else if (timed_out) {
      return false;
    }
  }
  return true;
}

//-------------------------------------------------------------------------------------------------
inline auto Tick::claimSlot() -> std::optional<unsigned> {
  auto claimed = claimed_slots_.load(std::memory_order_relaxed);
  for (;;) {
    const auto slot = static_cast<unsigned>(std::countr_one(claimed));
    if (slot >= NUM_SLOTS) {
      return std::nullopt;
    }
    if (claimed_slots_.compare_exchange_weak(claimed, claimed | (1U << slot),
                                             std::memory_order_seq_cst,
                                             std::memory_order_relaxed)) {
      return slot;
    }
  }
}

//-------------------------------------------------------------------------------------------------
inline void Tick::releaseSlot(unsigned slot) {
  deadlines_.at(slot).store(UNUSED, std::memory_order_relaxed);
  claimed_slots_.fetch_and(~(1U << slot), std::memory_order_seq_cst);
}

//-------------------------------------------------------------------------------------------------
inline auto Tick::sleep(std::uint32_t seen, std::uint32_t bits,
                        std::chrono::steady_clock::time_point until) -> bool {
  // FUTEX_WAIT_BITSET takes an absolute CLOCK_MONOTONIC time, which steady_clock uses on Linux
  const auto since_epoch = until.time_since_epoch();
  const auto sec = std::chrono::duration_cast<std::chrono::seconds>(since_epoch);
  const auto nsec = std::chrono::duration_cast<std::chrono::nanoseconds>(since_epoch - sec);
  const auto ts = timespec{ .tv_sec = sec.count(), .tv_nsec = nsec.count() };
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
  const auto result = syscall(SYS_futex, &count_, FUTEX_WAIT_BITSET, seen, &ts, nullptr, bits);
  if (result == 0) {
    return true;
  }

  const auto err = std::error_code(errno, std::system_category());
  if (err.value() == ETIMEDOUT) {
    return false;
  }
  if ((err.value() == EAGAIN) or (err.value() == EINTR)) {
    return true;
  }
  panic<Exception>("(futex_wait) " + err.message());
}

}  // namespace grape::clock
