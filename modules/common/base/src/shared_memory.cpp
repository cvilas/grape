//=================================================================================================
// Copyright (C) 2025 GRAPE Contributors
//=================================================================================================

#include "grape/shared_memory.h"

#include <cerrno>
#include <string_view>
#include <system_error>
#include <utility>

#include <fcntl.h>      // for O_RDONLY, O_RDWR, O_CREAT, O_EXCL, F_OFD_SETLK, F_OFD_GETLK
#include <sys/mman.h>   // for PROT_READ, shm_open, MAP_FAILED, MAP_SHARED
#include <sys/stat.h>   // for stat, fstat, S_IRGRP, S_IROTH, S_IRUSR, S_IWGRP
#include <sys/types.h>  // for off_t
#include <unistd.h>     // for close, ftruncate

#include "grape/utils/scope_guard.h"

namespace grape {

namespace {

//-------------------------------------------------------------------------------------------------
/// A write lock on the whole object: l_start = 0, l_len = 0 means 'to the end, however large'
auto wholeObjectLock() -> struct flock {
  auto lock = flock{};
  lock.l_type = F_WRLCK;
  lock.l_whence = SEEK_SET;
  return lock;
}

}  // namespace

//-------------------------------------------------------------------------------------------------
auto SharedMemory::exists(const std::string& name) -> bool {
  const auto fd = ::shm_open(name.c_str(), O_RDONLY, 0);
  const auto exists = (fd >= 0);
  if (exists) {
    ::close(fd);
  }
  // Note: Ignores shm_open failing with EMFILE or ENFILE (per-process or system-wide limit on
  // number of open file descriptors)
  return exists;
}

//-------------------------------------------------------------------------------------------------
auto SharedMemory::remove(const std::string& name) -> std::expected<void, Error> {
  const auto status = ::shm_unlink(name.c_str());
  if (status == 0) {
    return {};
  }
  const auto err = std::error_code(errno, std::system_category());
  return std::unexpected(Error{ "(shm_unlink) ", err.message() });
}

//-------------------------------------------------------------------------------------------------
auto SharedMemory::create(const std::string& name, std::size_t size, Access access)
    -> std::expected<SharedMemory, Error> {
  // Flags to specify shm file creation behaviour:
  // - O_CREAT: create shm path if it does not exist
  // - O_EXCL: raise error if shm path already exists before creation
  // - O_RDWR: must be specified to set shm size (later, using ftruncate())
  static constexpr auto OFLAGS = O_CREAT | O_EXCL | O_RDWR;

  // Flags to specify shm file access modes:
  // - User and group ownership are set from the corresponding effective IDs of the calling process
  // - The read/write/execute permission bits are set according to the low-order 9 bits of MODE,
  // except that those bits set in the process file mode creation mask (see umask(2)) are cleared
  // for the new object. (i.e. effective mode = MODE & ~umask)
  static constexpr auto MODE = S_IRUSR | S_IWUSR | S_IRGRP | S_IWGRP | S_IROTH;

  // const auto process_mask = umask(0);  // temporarily reset process mode so we can set any mode
  const auto fd = ::shm_open(name.c_str(), OFLAGS, MODE);
  // umask(process_mask);  // reinstate process mode mask
  if (fd == -1) {
    const auto err = std::error_code(errno, std::system_category());
    return std::unexpected(Error{ "(shm_open) ", err.message() });
  }
  auto keep_fd = false;
  const auto close_fd = ScopeGuard{ [fd, &keep_fd] {
    if (not keep_fd) {
      ::close(fd);
    }
  } };
  auto unlink_on_failure = true;
  const auto rollback = ScopeGuard{ [&name, &unlink_on_failure] {
    if (unlink_on_failure) {
      ::shm_unlink(name.c_str());
    }
  } };

  // set size of shared memory
  if (::ftruncate(fd, static_cast<off_t>(size)) == -1) {
    const auto err = std::error_code(errno, std::system_category());
    return std::unexpected(Error{ "(ftruncate) ", err.message() });
  }

  auto shm = map(fd, access);
  if (shm) {
    keep_fd = true;
    unlink_on_failure = false;
  }
  return shm;
}

//-------------------------------------------------------------------------------------------------
auto SharedMemory::open(const std::string& name, Access access)
    -> std::expected<SharedMemory, Error> {
  // Open existing shared memory object
  const auto oflag = ((access == Access::ReadWrite) ? O_RDWR : O_RDONLY);
  static constexpr auto MODE = 0;  // unused
  const auto fd = ::shm_open(name.c_str(), oflag, MODE);
  if (fd == -1) {
    const auto err = std::error_code(errno, std::system_category());
    return std::unexpected(Error{ "(shm_open) ", err.message() });
  }
  auto shm = map(fd, access);
  if (not shm) {
    ::close(fd);
  }
  return shm;
}

//-------------------------------------------------------------------------------------------------
auto SharedMemory::map(int fd, Access access) -> std::expected<SharedMemory, Error> {
  // the size of the object: for a new one, the size actually allocated
  struct stat stats{};
  if (::fstat(fd, &stats) == -1) {
    const auto err = std::error_code(errno, std::system_category());
    return std::unexpected(Error{ "(fstat) ", err.message() });
  }
  const auto size = static_cast<std::size_t>(stats.st_size);

  // Map shared memory to this process address space with the desired memory protection
  /// @note mmap allocates memory as multiples of page size (sysconf(_SC_PAGESIZE)) even if
  /// requested size is less than page_size.
  /// @note The address returned is page aligned and meets the alignment requirement of any data
  /// type on the host
  static constexpr auto OFFSET = 0;
  const auto prot = ((access == Access::ReadWrite) ? (PROT_READ | PROT_WRITE) : PROT_READ);
  auto* shm_area = ::mmap(nullptr, size, prot, MAP_SHARED, fd, OFFSET);
  if (shm_area == MAP_FAILED) {
    const auto err = std::error_code(errno, std::system_category());
    return std::unexpected(Error{ "(mmap) ", err.message() });
  }

  SharedMemory shm;
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
  shm.data_ = std::span<std::byte>{ reinterpret_cast<std::byte*>(shm_area), size };
  shm.fd_ = fd;
  return shm;
}

//-------------------------------------------------------------------------------------------------
// Not const, though no member changes: the lock is state of the region, held through fd_
// NOLINTNEXTLINE(readability-make-member-function-const)
auto SharedMemory::tryLock() -> bool {
  auto lock = wholeObjectLock();
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
  return (fd_ >= 0) && (::fcntl(fd_, F_OFD_SETLK, &lock) == 0);
}

//-------------------------------------------------------------------------------------------------
auto SharedMemory::isLocked() const -> bool {
  // F_OFD_GETLK reports a lock that would conflict with the one described, without taking it
  auto lock = wholeObjectLock();
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
  return (fd_ >= 0) && (::fcntl(fd_, F_OFD_GETLK, &lock) == 0) && (lock.l_type != F_UNLCK);
}

//-------------------------------------------------------------------------------------------------
void SharedMemory::close() {
  if (not data_.empty()) {
    ::munmap(data_.data(), data_.size_bytes());
    data_ = {};
  }
  if (fd_ >= 0) {
    ::close(fd_);  // releases any lock
    fd_ = -1;
  }
}

//-------------------------------------------------------------------------------------------------
SharedMemory::~SharedMemory() {
  close();
}

//-------------------------------------------------------------------------------------------------
SharedMemory::SharedMemory(SharedMemory&& other) noexcept
  : data_(std::exchange(other.data_, {})), fd_(std::exchange(other.fd_, -1)) {
}

//-------------------------------------------------------------------------------------------------
auto SharedMemory::operator=(SharedMemory&& other) noexcept -> SharedMemory& {
  if (this != &other) {
    close();  // Clean up current state
    data_ = std::exchange(other.data_, {});
    fd_ = std::exchange(other.fd_, -1);
  }
  return *this;
}

}  // namespace grape
