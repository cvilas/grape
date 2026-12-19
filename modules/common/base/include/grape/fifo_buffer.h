//=================================================================================================
// Copyright (C) 2018 GRAPE Contributors
//=================================================================================================

#pragma once

#include <algorithm>
#include <atomic>
#include <concepts>
#include <cstddef>
#include <functional>
#include <span>
#include <vector>

#include "grape/exception.h"

namespace grape {

//=================================================================================================
/// Lock-free, non-blocking, multi-producer-single-consumer in-place modifiable raw FIFO buffer
///
/// Implementation follows Dmitry Vyukov's bounded MPMC queue, specialised for a single consumer. 
///
class FIFOBuffer {  // NOLINT(clang-analyzer-optin.performance.Padding)
public:
  /// Buffer configuration options
  struct Config {
    std::size_t frame_length;  //!< Length of a single frame in bytes
    std::size_t num_frames;    //!< Number of frames in the buffer
  };

  /// Construct a buffer with the specified options
  explicit FIFOBuffer(const Config& options);

  /// Attempt to write a frame in-place without blocking.
  /// @param func Writing function: `void(std::span<std::byte>)`
  /// @note Can be called concurrently from multiple threads.
  /// @return false if buffer is full and has no more space to write, else true.
  template <std::invocable<std::span<std::byte>> F>
  [[nodiscard]] auto visitToWrite(F&& func) -> bool;

  /// Attempt to read a frame in-place without blocking.
  /// @param func Reading function: `void(std::span<const std::byte>)`
  /// @note Should not be called concurrently from multiple threads without mutual exclusion.
  /// @return false if buffer has no more items to read, else true
  template <std::invocable<std::span<const std::byte>> F>
  [[nodiscard]] auto visitToRead(F&& func) -> bool;

  /// @return The number of items in queue.
  [[nodiscard]] auto count() const noexcept -> std::size_t;

private:
  /// Fixed rather than std::hardware_destructive_interference_size, which may vary the ABI. 128
  /// bytes is the line size on Apple silicon, and x86 prefetches lines in pairs.
  static constexpr auto CACHE_LINE = 128UZ;
  static_assert(std::atomic_size_t::is_always_lock_free);

  [[nodiscard]] auto frame(std::size_t slot) -> std::span<std::byte> {
    return std::span{ frames_ }.subspan(slot * config_.frame_length, config_.frame_length);
  }

  // A write position p goes to slot p % num_frames. The slot's sequence number is p while the slot
  // is free for that write, and p + 1 once the frame is written and can be read. Sequence numbers
  // are packed, so that one cache line transfer between threads serves many frames.
  Config config_;
  std::vector<std::atomic_size_t> sequences_;
  std::vector<std::byte> frames_;

  alignas(CACHE_LINE) std::atomic_size_t head_{ 0 };  //!< next position to write, by producers
  alignas(CACHE_LINE) std::atomic_size_t tail_{ 0 };  //!< next position to read, by the consumer
  std::size_t tail_slot_{ 0 };  //!< tail_ % num_frames, kept by the consumer (see visitToRead)
};

//-------------------------------------------------------------------------------------------------
inline FIFOBuffer::FIFOBuffer(const Config& options)
  : config_(options)
  , sequences_(options.num_frames)
  , frames_(options.num_frames * options.frame_length) {
  if (options.num_frames == 0) {
    panic("FIFOBuffer requires at least one frame");
  }
  for (auto slot = 0UZ; slot < options.num_frames; ++slot) {
    sequences_.at(slot).store(slot, std::memory_order_relaxed);
  }
}

//-------------------------------------------------------------------------------------------------
template <std::invocable<std::span<std::byte>> F>
auto FIFOBuffer::visitToWrite(F&& func) -> bool {
  auto position = head_.load(std::memory_order_relaxed);
  auto slot = 0UZ;
  while (true) {
    slot = position % config_.num_frames;
    const auto seq = sequences_.at(slot).load(std::memory_order_acquire);
    if (seq == position) {
      // slot is free in this lap: claim it
      if (head_.compare_exchange_weak(position, position + 1, std::memory_order_relaxed)) {
        break;
      }
    } else if (seq < position) {
      // slot still holds the frame from the previous lap: buffer is full
      return false;
    } else {
      // another producer claimed the slot first
      position = head_.load(std::memory_order_relaxed);
    }
  }

  std::invoke(std::forward<F>(func), frame(slot));
  sequences_.at(slot).store(position + 1, std::memory_order_release);
  return true;
}

//-------------------------------------------------------------------------------------------------
template <std::invocable<std::span<const std::byte>> F>
auto FIFOBuffer::visitToRead(F&& func) -> bool {
  // The slot is tracked separately rather than computed from tail_, so that the sequence number
  // load does not wait on tail_. This is several times faster when threads are on different cores.
  const auto position = tail_.load(std::memory_order_relaxed);
  auto& seq = sequences_.at(tail_slot_);
  if (seq.load(std::memory_order_acquire) != position + 1) {
    // empty, or a producer is still writing the frame
    return false;
  }

  std::invoke(std::forward<F>(func), std::span<const std::byte>{ frame(tail_slot_) });
  seq.store(position + config_.num_frames, std::memory_order_release);
  tail_.store(position + 1, std::memory_order_release);
  tail_slot_ = (tail_slot_ + 1 == config_.num_frames) ? 0 : tail_slot_ + 1;
  return true;
}

//-------------------------------------------------------------------------------------------------
inline auto FIFOBuffer::count() const noexcept -> std::size_t {
  // Load tail first, so head is not behind it. Clamp, since head may have moved on since.
  const auto tail = tail_.load(std::memory_order_acquire);
  const auto head = head_.load(std::memory_order_relaxed);
  return std::min(head - tail, config_.num_frames);
}

}  // namespace grape
