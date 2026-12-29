//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <algorithm>  // for max
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>  // for is_invocable_r_v
#include <utility>      // for forward

#include "grape/error.h"
#include "grape/shared_memory.h"
#include "grape/utils/enums.h"

//=================================================================================================
/// Single-producer multi-consumer lock-free ring buffer over shared memory.
///
/// - Each Writer creates its own ring. When it exits or restarts, Readers finish reading the old
///   ring, then get Status::Retired and must reconnect.
/// - Only one Writer is allowed at a time, enforced by an OS lock that is released even if it
///   crashes. A child forked without exec shares the lock.
/// - The Writer never waits for slow Readers. It overwrites the oldest frames.
/// - Multiple independent Readers are supported, each tracking their own read position.
/// - Readers can reside in different processes on the same host.
/// - A Reader that falls too far behind will have frames dropped to catch up.
//=================================================================================================

namespace grape::spmcq {

//-------------------------------------------------------------------------------------------------
/// Buffer configuration options
struct Config {
  static constexpr auto MIN_FRAME_LENGTH = 1U;
  static constexpr auto MIN_FRAMES = 2U;
  std::size_t frame_length{ MIN_FRAME_LENGTH };  //!< Length of a single frame in bytes
  std::size_t num_frames{ MIN_FRAMES };          //!< Number of frames in the buffer
};

//=================================================================================================
/// Creates a ring buffer and provides methods to write data to it
///
class Writer {
public:
  /// Creates the ring buffer. Replaces one left by a writer that crashed, but fails if another
  /// writer is alive.
  /// @param name A uniquely identifying name for the ring buffer
  /// @param config Buffer configuration parameters
  /// @param metadata (Optional) Static user-defined data shared with readers (e.g. a schema for
  ///        interpreting the frame data, encoding, etc).
  /// @return A writer to write data into buffer, or an error message
  [[nodiscard]] static auto create(std::string_view name, const Config& config,
                                   std::span<const std::byte> metadata = {})
      -> std::expected<Writer, Error>;

  /// Write a frame in-place. Never waits for Readers.
  /// @param fn Function that fills the frame, or returns false to abort the write.
  /// @note Must not be called concurrently.
  template <typename F>
    requires std::is_invocable_r_v<bool, F, std::span<std::byte>>
  void visit(F&& fn);

  /// Retires the ring buffer
  ~Writer();
  Writer(Writer&&) noexcept = default;
  Writer(const Writer&) = delete;
  auto operator=(const Writer&) -> Writer& = delete;
  auto operator=(Writer&&) -> Writer& = delete;

private:
  explicit Writer(SharedMemory shm);
  SharedMemory shm_;
  Config config_;
  std::span<std::byte> frames_;
  std::atomic<std::uint64_t>* shared_write_count_;
  std::uint64_t write_count_{};  //!< same as the shared count, but faster to read
};

//=================================================================================================
/// Connects to an existing ring buffer to read data.
class Reader {
public:
  /// Read operation policy
  enum class Policy : std::uint8_t {
    Next,    //!< Read the next unread frame
    Latest,  //!< Read the latest frame, skipping any intermediate frames
  };

  /// Read operation status codes
  enum class Status : std::uint8_t {
    Empty,     //!< No unread frames
    Retired,   //!< No unread frames, nor will there be: the writer exited or restarted. Reconnect
    Dropped,   //!< Reader fell too far behind; frames dropped to catch up. No valid data returned
    Canceled,  //!< Read function returned false. No valid data returned
    Ok,        //!< Frame read successfully
  };

  /// Open an existing buffer for reading.
  /// @param name Identifying name of the buffer
  /// @return A Reader on success, or an error if the buffer does not exist or is not ready:
  /// retry.
  [[nodiscard]] static auto connect(std::string_view name) -> std::expected<Reader, Error>;

  /// @return buffer configuration parameters
  [[nodiscard]] auto config() const -> Config;

  /// @return static user data associated with the buffer
  [[nodiscard]] auto metadata() const -> std::span<const std::byte>;

  /// @return false if the writer exited or crashed. After a crash, visit() returns Status::Empty
  /// until another writer replaces the ring.
  /// @note Makes a system call: keep it out of real-time loops.
  [[nodiscard]] auto hasWriter() const -> bool;

  /// Read a frame in-place.
  /// @param fn Function that reads the frame, or returns false to leave it unread. The Writer may
  /// overwrite the frame meanwhile: do not trust what was read unless visit() returns Status::Ok.
  /// @param policy Which frame to read
  /// @note Must not be called concurrently.
  template <typename F>
    requires std::is_invocable_r_v<bool, F, std::span<const std::byte>>
  [[nodiscard]] auto visit(F&& fn, Policy policy = Policy::Next) -> Status;

private:
  explicit Reader(SharedMemory shm);
  [[nodiscard]] auto statusWhenDrained() const -> Status;
  SharedMemory shm_;
  Config config_;
  std::span<const std::byte> frames_;
  const std::atomic<std::uint64_t>* shared_write_count_;
  std::uint64_t read_count_{};
};

//-------------------------------------------------------------------------------------------------
template <typename F>
  requires std::is_invocable_r_v<bool, F, std::span<std::byte>>
void Writer::visit(F&& fn) {
  const auto frame_start = (write_count_ % config_.num_frames) * config_.frame_length;

  // Readers must see the last write_count before they can see this frame change
  std::atomic_thread_fence(std::memory_order_release);

  if (std::invoke(std::forward<F>(fn), frames_.subspan(frame_start, config_.frame_length))) {
    ++write_count_;
    shared_write_count_->store(write_count_, std::memory_order_release);
  }
}

//-------------------------------------------------------------------------------------------------
template <typename F>
  requires std::is_invocable_r_v<bool, F, std::span<const std::byte>>
[[nodiscard]] auto Reader::visit(F&& fn, Policy policy) -> Status {
  const auto write_count = shared_write_count_->load(std::memory_order_acquire);

  if ((policy == Policy::Latest) and (write_count > 0UL)) {
    read_count_ = std::max(read_count_, write_count - 1UL);  // never back to a frame already read
  }

  const auto read_lag = write_count - read_count_;
  if (read_lag == 0UL) {
    return statusWhenDrained();
  }

  // Lapped: the frame is overwritten, or about to be. Catch up
  if (read_lag >= config_.num_frames) {
    read_count_ = write_count;
    return Status::Dropped;
  }

  const auto frame_start = (read_count_ % config_.num_frames) * config_.frame_length;
  if (not std::invoke(std::forward<F>(fn), frames_.subspan(frame_start, config_.frame_length))) {
    return Status::Canceled;
  }

  // Lapped while reading? The frame must be read before write_count is checked again
  std::atomic_thread_fence(std::memory_order_acquire);
  const auto write_count_post_read = shared_write_count_->load(std::memory_order_relaxed);
  if ((write_count_post_read - read_count_) >= config_.num_frames) {
    read_count_ = write_count_post_read;
    return Status::Dropped;
  }
  read_count_++;
  return Status::Ok;
}

//-------------------------------------------------------------------------------------------------
[[nodiscard]] constexpr auto toString(Reader::Status st) -> std::string_view {
  return enums::name(st);
}

}  // namespace grape::spmcq
