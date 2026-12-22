//=================================================================================================
// Copyright (C) 2025 GRAPE Contributors
//=================================================================================================

#include "grape/shared_memory.h"

#include <cerrno>
#include <string_view>
#include <system_error>
#include <tuple>    // for ignore
#include <utility>  // for exchange, in_range

#include <fcntl.h>      // for O_RDONLY, O_RDWR, O_CREAT, O_EXCL, F_OFD_SETLK, F_OFD_GETLK
#include <sys/mman.h>   // for PROT_READ, shm_open, MAP_FAILED, MAP_SHARED
#include <sys/stat.h>   // for stat, fstat, S_IRGRP, S_IROTH, S_IRUSR, S_IWGRP
#include <sys/types.h>  // for off_t
#include <unistd.h>     // for close, ftruncate

#include "grape/utils/scope_guard.h"

namespace grape {

namespace {

// Flags to specify shm file access modes:
// - User and group ownership are set from the corresponding effective IDs of the calling process
// - The read/write/execute permission bits are set according to the low-order 9 bits of MODE,
// except that those bits set in the process file mode creation mask (see umask(2)) are cleared
// for the new object. (i.e. effective mode = MODE & ~umask)
constexpr auto MODE = S_IRUSR | S_IWUSR | S_IRGRP | S_IWGRP | S_IROTH;

//-------------------------------------------------------------------------------------------------
auto systemError(const char* call) -> grape::Error {
  const auto err = std::error_code(errno, std::system_category());
  return grape::Error{ call, err.message() };
}

//-------------------------------------------------------------------------------------------------
/// A write lock on the whole object: l_start = 0, l_len = 0 means 'to the end, however large'
auto wholeObjectLock() -> struct flock {
  auto lock = flock{};
  lock.l_type = F_WRLCK;
  lock.l_whence = SEEK_SET;
  return lock;
}

//-------------------------------------------------------------------------------------------------
/// @return true if a region of this size can be created
constexpr auto isValidSize(std::size_t size) -> bool {
  return (size > 0) and std::in_range<off_t>(size);
}

//-------------------------------------------------------------------------------------------------
/// Sizes an empty object and reserves its memory, zero-filled. Unlike with ftruncate(), running out
/// of memory is an error here, not a SIGBUS at some later write.
auto reserve(int fd, std::size_t size) -> std::expected<void, grape::Error> {
  auto err = EINTR;
  while (err == EINTR) {
    err = ::posix_fallocate(fd, 0, static_cast<off_t>(size));  // returns the error; errno is unset
  }
  if (err != 0) {
    const auto code = std::error_code(err, std::system_category());
    return std::unexpected(grape::Error{ "(posix_fallocate) ", code.message() });
  }
  return {};
}

//-------------------------------------------------------------------------------------------------
/// @return true if the name refers to the object open as fd. The object cannot be freed while fd
/// is open, so its inode number cannot be reused by another.
auto isNamed(const std::string& name, int fd) -> std::expected<bool, grape::Error> {
  const auto named_fd = ::shm_open(name.c_str(), O_RDONLY, 0);
  if (named_fd == -1) {
    if (errno == ENOENT) {
      return false;
    }
    return std::unexpected(systemError("(shm_open) "));
  }
  const auto close_named = grape::ScopeGuard{ [named_fd] { ::close(named_fd); } };
  struct stat named{};
  struct stat opened{};
  if ((::fstat(named_fd, &named) == -1) or (::fstat(fd, &opened) == -1)) {
    return std::unexpected(systemError("(fstat) "));  // before close() can change errno
  }
  return (named.st_dev == opened.st_dev) and (named.st_ino == opened.st_ino);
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
SharedMemory::SharedMemory(int fd) : fd_(fd) {
}

//-------------------------------------------------------------------------------------------------
auto SharedMemory::create(const std::string& name, std::size_t size, Access access)
    -> std::expected<SharedMemory, Error> {
  if (not isValidSize(size)) {
    return std::unexpected(Error{ "Invalid shared memory size" });
  }

  // Flags to specify shm file creation behaviour:
  // - O_CREAT: create shm path if it does not exist
  // - O_EXCL: raise error if shm path already exists before creation
  // - O_RDWR: must be specified to set shm size
  static constexpr auto OFLAGS = O_CREAT | O_EXCL | O_RDWR;
  const auto fd = ::shm_open(name.c_str(), OFLAGS, MODE);
  if (fd == -1) {
    return std::unexpected(systemError("(shm_open) "));
  }
  auto shm = SharedMemory{ fd };
  const auto mapped = reserve(fd, size).and_then([&] { return shm.map(access); });
  if (not mapped) {
    ::shm_unlink(name.c_str());
    return std::unexpected(mapped.error());
  }
  return shm;
}

//-------------------------------------------------------------------------------------------------
auto SharedMemory::open(const std::string& name, Access access)
    -> std::expected<SharedMemory, Error> {
  static constexpr auto UNUSED_MODE = 0;
  const auto oflag = ((access == Access::ReadWrite) ? O_RDWR : O_RDONLY);
  const auto fd = ::shm_open(name.c_str(), oflag, UNUSED_MODE);
  if (fd == -1) {
    return std::unexpected(systemError("(shm_open) "));
  }
  auto shm = SharedMemory{ fd };
  if (const auto mapped = shm.map(access); not mapped) {
    return std::unexpected(mapped.error());
  }
  if (shm.data().empty()) {  // not yet sized by its creator
    return std::unexpected(Error{ "(open) region is empty" });
  }
  return shm;
}

//-------------------------------------------------------------------------------------------------
auto SharedMemory::own(const std::string& name) -> std::expected<SharedMemory, Error> {
  return lock(name, O_RDWR);
}

//-------------------------------------------------------------------------------------------------
auto SharedMemory::own(const std::string& name, std::size_t size)
    -> std::expected<SharedMemory, Error> {
  if (not isValidSize(size)) {
    return std::unexpected(Error{ "Invalid shared memory size" });
  }
  auto shm = lock(name, O_RDWR | O_CREAT);
  if (shm and shm->data().empty()) {  // new, or its creator died before sizing it
    const auto mapped =
        reserve(shm->fd_, size).and_then([&] { return shm->map(Access::ReadWrite); });
    if (not mapped) {
      std::ignore = shm->unlink();
      shm = std::unexpected(mapped.error());
    }
  }
  return shm;
}

//-------------------------------------------------------------------------------------------------
auto SharedMemory::lock(const std::string& name, int oflag) -> std::expected<SharedMemory, Error> {
  // Between opening the name and locking what it opened, another owner may unlink the name and a
  // third create it anew: the lock is then on a region the name no longer refers to. Owners unlink
  // only while holding the lock, so a check made once it is held stays true. Each retry follows
  // an unlink by another owner.
  while (true) {
    const auto fd = ::shm_open(name.c_str(), oflag, MODE);
    if (fd == -1) {
      return std::unexpected(systemError("(shm_open) "));
    }
    auto shm = SharedMemory{ fd };

    auto whole_object = wholeObjectLock();
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
    if (::fcntl(fd, F_OFD_SETLK, &whole_object) == -1) {
      if ((errno == EAGAIN) or (errno == EACCES)) {
        return std::unexpected(Error{ "(own) another owner holds it" });
      }
      return std::unexpected(systemError("(fcntl) "));
    }
    const auto named = isNamed(name, fd);
    if (not named) {
      return std::unexpected(named.error());
    }
    if (not *named) {
      continue;
    }
    if (const auto mapped = shm.map(Access::ReadWrite); not mapped) {
      return std::unexpected(mapped.error());
    }
    shm.owned_ = name;
    return shm;
  }
}

//-------------------------------------------------------------------------------------------------
auto SharedMemory::unlink() -> std::expected<void, Error> {
  if (owned_.empty()) {
    return std::unexpected(Error{ "(unlink) not owned, or already unlinked" });
  }
  // Once unlinked, the name may go to another region: never unlink it again from here
  return remove(std::exchange(owned_, {}));
}

//-------------------------------------------------------------------------------------------------
auto SharedMemory::map(Access access) -> std::expected<void, Error> {
  struct stat stats{};
  if (::fstat(fd_, &stats) == -1) {
    return std::unexpected(systemError("(fstat) "));
  }
  const auto size = static_cast<std::size_t>(stats.st_size);
  if (size == 0) {
    return {};  // mmap() refuses an empty mapping
  }

  // Map shared memory to this process address space with the desired memory protection
  /// @note mmap allocates memory as multiples of page size (sysconf(_SC_PAGESIZE)) even if
  /// requested size is less than page_size.
  /// @note The address returned is page aligned and meets the alignment requirement of any data
  /// type on the host
  static constexpr auto OFFSET = 0;
  const auto prot = ((access == Access::ReadWrite) ? (PROT_READ | PROT_WRITE) : PROT_READ);
  auto* shm_area = ::mmap(nullptr, size, prot, MAP_SHARED, fd_, OFFSET);
  if (shm_area == MAP_FAILED) {
    return std::unexpected(systemError("(mmap) "));
  }
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
  data_ = std::span<std::byte>{ reinterpret_cast<std::byte*>(shm_area), size };
  return {};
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
  owned_.clear();
}

//-------------------------------------------------------------------------------------------------
SharedMemory::~SharedMemory() {
  close();
}

//-------------------------------------------------------------------------------------------------
SharedMemory::SharedMemory(SharedMemory&& other) noexcept
  : data_(std::exchange(other.data_, {}))
  , fd_(std::exchange(other.fd_, -1))
  , owned_(std::exchange(other.owned_, {})) {
}

//-------------------------------------------------------------------------------------------------
auto SharedMemory::operator=(SharedMemory&& other) noexcept -> SharedMemory& {
  if (this != &other) {
    close();  // Clean up current state
    data_ = std::exchange(other.data_, {});
    fd_ = std::exchange(other.fd_, -1);
    owned_ = std::exchange(other.owned_, {});
  }
  return *this;
}

}  // namespace grape
