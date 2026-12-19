//=================================================================================================
// Copyright (C) 2018 GRAPE Contributors
//=================================================================================================

#pragma once

#include <atomic>
#include <concepts>
#include <cstddef>
#include <limits>
#include <memory>
#include <new>
#include <span>
#include <type_traits>

#include "grape/exception.h"

namespace grape {

//=================================================================================================
/// Lock-free, non-blocking, multi-producer-single-consumer in-place modifiable raw FIFO buffer
///
/// A bounded MPSC specialization of Vyukov's sequence-number queue
/// (https://www.1024cores.net/home/lock-free-algorithms/queues/bounded-mpmc-queue). Every slot
/// carries a sequence number:
/// - `sequence == pos`: the slot is free for the write at position `pos`
/// - `sequence == pos + 1`: the slot holds the frame written at `pos`
///
/// Producers claim positions with compare-and-swap. The single consumer owns its position and
/// needs no read-modify-write. Keeping each sequence number and frame in its own cache-line-aligned
/// slot avoids producers invalidating one another's sequence data, at the cost of padding small
/// frames.
// The padding the analyser reports is intended: it keeps head_ and tail_ on their own cache lines.
class FIFOBuffer {  // NOLINT(clang-analyzer-optin.performance.Padding)
public:
  /// Buffer configuration options
  struct Config {
    std::size_t frame_length;  //!< Length of a single frame in bytes
    std::size_t num_frames;    //!< Number of frames in the buffer
  };

  /// Construct a buffer with the specified options
  /// @throws Exception if num_frames is 0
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

  /// @return The number of items in queue, including any still being written.
  [[nodiscard]] auto count() const noexcept -> std::size_t;

private:
  using Sequence = std::atomic_size_t;
  static_assert(Sequence::is_always_lock_free);
  static_assert(std::is_trivially_destructible_v<Sequence>);
  // Cache line size of x86-64 and of the Arm cores grape targets. Not
  // std::hardware_destructive_interference_size, which can vary with compiler flags and so
  // isn't safe to use in a header.
  static constexpr auto CACHE_LINE = 128UZ;  // Apple M-series lines; x86 fetches line pairs
  static constexpr auto FRAME_OFFSET = alignof(std::max_align_t);  // frame follows the sequence
  static constexpr auto MAX_SIZE = std::numeric_limits<std::size_t>::max();
  static_assert(sizeof(Sequence) <= FRAME_OFFSET);
  static_assert(CACHE_LINE % alignof(Sequence) == 0);

  struct AlignedDelete {
    void operator()(std::byte* ptr) const noexcept {
      ::operator delete(ptr, std::align_val_t{ CACHE_LINE });
    }
  };

  // Positions count every write since construction. Position p uses slot p % num_frames_.
  std::size_t frame_length_;
  std::size_t num_frames_;
  std::size_t slot_stride_{ 0 };  //!< bytes per slot: sequence + frame, rounded to cache line
  std::unique_ptr<std::byte, AlignedDelete> allocation_;
  std::span<std::byte> slots_;

  // Each on its own cache line, so that a write by one thread doesn't evict what another reads
  alignas(CACHE_LINE) std::atomic_size_t head_{ 0 };  //!< next position to write, by producers
  alignas(CACHE_LINE) std::atomic_size_t tail_{ 0 };  //!< next position to read, by the consumer
  std::size_t tail_slot_{ 0 };  //!< tail_ % num_frames_, kept by the consumer to avoid dividing
};

//-------------------------------------------------------------------------------------------------
inline FIFOBuffer::FIFOBuffer(const Config& options)
  : frame_length_(options.frame_length), num_frames_(options.num_frames) {
  if (num_frames_ == 0) {
    panic("FIFOBuffer needs at least one frame");
  }
  if (frame_length_ > MAX_SIZE - FRAME_OFFSET - (CACHE_LINE - 1)) {
    panic("FIFOBuffer frame length is too large");
  }
  slot_stride_ = ((FRAME_OFFSET + frame_length_ + CACHE_LINE - 1) / CACHE_LINE) * CACHE_LINE;
  if (num_frames_ > MAX_SIZE / slot_stride_) {
    panic("FIFOBuffer allocation size is too large");
  }
  const auto allocation_size = num_frames_ * slot_stride_;
  allocation_.reset(
      static_cast<std::byte*>(::operator new(allocation_size, std::align_val_t{ CACHE_LINE })));
  slots_ = std::span<std::byte>{ allocation_.get(), allocation_size };
  for (auto slot = 0UZ; slot < num_frames_; ++slot) {
    const auto slot_bytes = slots_.subspan(slot * slot_stride_, slot_stride_);
    new (slot_bytes.data()) Sequence{ slot };
  }
}

//-------------------------------------------------------------------------------------------------
template <std::invocable<std::span<std::byte>> F>
auto FIFOBuffer::visitToWrite(F&& func) -> bool {
  auto pos = head_.load(std::memory_order_relaxed);
  auto slot = 0UZ;
  for (;;) {
    slot = pos % num_frames_;
    const auto slot_bytes = slots_.subspan(slot * slot_stride_, slot_stride_);
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    auto* const sequence_ptr = reinterpret_cast<Sequence*>(slot_bytes.data());
    const auto seq = std::launder(sequence_ptr)->load(std::memory_order_acquire);
    const auto diff = seq - pos;
    if (diff == 0) {
      // Slot is free for this position. Claim it, or learn the position another producer took.
      if (head_.compare_exchange_weak(pos, pos + 1, std::memory_order_relaxed)) {
        break;
      }
    } else if (diff > MAX_SIZE / 2) {
      return false;  // full: the slot still holds the frame from one lap earlier
    } else {
      pos = head_.load(std::memory_order_relaxed);  // another producer claimed this position
    }
  }

  const auto slot_bytes = slots_.subspan(slot * slot_stride_, slot_stride_);
  std::forward<F>(func)(slot_bytes.subspan(FRAME_OFFSET, frame_length_));
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
  auto* const sequence_ptr = reinterpret_cast<Sequence*>(slot_bytes.data());
  std::launder(sequence_ptr)->store(pos + 1, std::memory_order_release);  // publish the frame
  return true;
}

//-------------------------------------------------------------------------------------------------
template <std::invocable<std::span<const std::byte>> F>
auto FIFOBuffer::visitToRead(F&& func) -> bool {
  const auto pos = tail_.load(std::memory_order_relaxed);
  const auto slot_bytes = slots_.subspan(tail_slot_ * slot_stride_, slot_stride_);
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
  auto* const sequence_ptr = reinterpret_cast<Sequence*>(slot_bytes.data());
  auto& seq = *std::launder(sequence_ptr);
  if (seq.load(std::memory_order_acquire) != pos + 1) {
    return false;  // empty, or a producer is still writing this frame
  }

  std::forward<F>(func)(
      std::span<const std::byte>(slot_bytes.subspan(FRAME_OFFSET, frame_length_)));
  seq.store(pos + num_frames_, std::memory_order_release);  // free for the write one lap later
  tail_.store(pos + 1, std::memory_order_release);
  if (++tail_slot_ == num_frames_) {
    tail_slot_ = 0;
  }
  return true;
}

//-------------------------------------------------------------------------------------------------
inline auto FIFOBuffer::count() const noexcept -> std::size_t {
  // tail_ first: head_ only grows, and is at least the tail_ read before it
  const auto tail = tail_.load(std::memory_order_acquire);
  return head_.load(std::memory_order_relaxed) - tail;
}

}  // namespace grape
