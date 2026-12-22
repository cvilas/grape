//=================================================================================================
// Copyright (C) 2025 GRAPE Contributors
//=================================================================================================

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>

#include "grape/error.h"

namespace grape {

//=================================================================================================
/// Creates or maps shared memory accessible across processes
///
class SharedMemory {
public:
  enum class Access : std::uint8_t { ReadOnly, ReadWrite };

  /// Checks for existence of a shared memory region.
  /// @param name Identifying name.
  /// @return true if it exists.
  [[nodiscard]] static auto exists(const std::string& name) -> bool;

  /// Removes visibility of a shared memory region.
  /// @note Until removed, a shared memory region remains persistent on the host, and can be
  /// reopened to access data contained within it.
  /// @note After remove(), new processes will not be able to open() the shared memory region, but
  /// existing processes still operating on them continue to have access until they exit or call
  /// close() on the region.
  /// @note Calling create() after remove() with the same name will create a whole new shared memory
  /// region. But beware that the previously removed shared memory region of the same name may still
  /// be in use in some processes.
  /// @param name Identifying name.
  /// @return nothing if successfully removed, else an error.
  [[nodiscard]] static auto remove(const std::string& name) -> std::expected<void, Error>;

  /// Create a shared memory region and map it to caller's process address space.
  /// @note Call data() to access mapped memory region.
  /// @note If the named shared memory region already exists, this call will fail.
  /// @param name Unique identifying name for the shared memory. The name should have a leading '/'
  /// and not contain additional '/' characters.
  /// @param size The number of bytes to allocate in the shared region. The memory is reserved here:
  /// if there is not enough, this call fails.
  /// @param access Requested access rights.
  /// @return A memory segment mapped to process address space on success, else error.
  [[nodiscard]] static auto create(const std::string& name, std::size_t size, Access access)
      -> std::expected<SharedMemory, Error>;

  /// Open a pre-existing shared memory region and map it to caller's process address space.
  /// @note Call data() to access mapped memory region.
  /// @note If the named shared memory region does not exist, this call will fail.
  /// @param name Identifying name for the shared memory.
  /// @param access Requested access rights.
  /// @return A memory segment mapped to process address space on success, else error.
  [[nodiscard]] static auto open(const std::string& name, Access access)
      -> std::expected<SharedMemory, Error>;

  /// Opens an existing region for reading and writing, and becomes its owner: takes an exclusive
  /// lock on it, held until close(). The OS releases the lock when the process exits, however it
  /// exits, so it marks a live owner where a flag in the region could not.
  ///
  /// On success, the name refers to the region, and keeps referring to it while the lock is held:
  /// owners unlink a name only through unlink(), so only while holding its lock. (The lock is
  /// advisory: remove(), create() and other processes can still unlink the name.)
  ///
  /// @param name Identifying name for the shared memory.
  /// @return The region, or an error if there is none or another owner holds it. Its data() is
  /// empty if its creator died before sizing it.
  /// @note Linux: an open file description lock (fcntl F_OFD_SETLK). A child forked without exec
  /// shares the lock, and holds it after the parent exits.
  [[nodiscard]] static auto own(const std::string& name) -> std::expected<SharedMemory, Error>;

  /// As above, but creates the region, zero-filled, if there is none.
  /// @param size The number of bytes to allocate if creating it. An existing region keeps its size,
  /// so that no process sees its mapping shrink: check the size of data().
  [[nodiscard]] static auto own(const std::string& name, std::size_t size)
      -> std::expected<SharedMemory, Error>;

  /// Removes the name of a region this owns. The region stays mapped and locked until close(). Once
  /// done, the next owner of the name gets another region.
  /// @return nothing on success, else an error (also if not owned, or already unlinked).
  [[nodiscard]] auto unlink() -> std::expected<void, Error>;

  /// Checks for an owner (see own()) other than this region, without becoming one.
  /// @return true if another open region owns it (this region's own lock does not count)
  [[nodiscard]] auto isLocked() const -> bool;

  /// @return Raw access to shared memory segment
  /// @note Caller is responsible for safe synchronous access from multiple processes/threads.
  /// @note Caller is responsible for respecting access rights. Writing into read-only region will
  /// result in a segfault.
  [[nodiscard]] auto data() const -> std::span<std::byte>;

  /// Unmap the shared memory segment from the caller's process address space, and release any lock.
  /// @note To use the segment again, call open().
  /// @note Accessing shared memory region (using data()) after close() will result in a segfault.
  /// @note The OS will unmap any open shared memory automatically when the process exits. However,
  /// it is good practise to explicitly call close() when done with the region to avoid memory leaks
  /// or exhaustion.
  void close();

  ~SharedMemory();
  SharedMemory(const SharedMemory&) = delete;
  auto operator=(const SharedMemory&) -> SharedMemory& = delete;
  SharedMemory(SharedMemory&& other) noexcept;
  auto operator=(SharedMemory&& other) noexcept -> SharedMemory&;

private:
  explicit SharedMemory(int fd);  //!< Takes fd. Call create(), open() or own() instead
  [[nodiscard]] static auto lock(const std::string& name, int oflag)
      -> std::expected<SharedMemory, Error>;
  [[nodiscard]] auto map(Access access) -> std::expected<void, Error>;
  std::span<std::byte> data_;
  int fd_{ -1 };       //!< Kept open while mapped: a lock lives as long as its descriptor
  std::string owned_;  //!< The name, while this owns it and it is not unlinked; else empty
};

//-------------------------------------------------------------------------------------------------
inline auto SharedMemory::data() const -> std::span<std::byte> {
  return data_;
}

}  // namespace grape
