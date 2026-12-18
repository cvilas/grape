//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/realtime/spmcq.h"

#include <algorithm>  // for __copy, copy
#include <atomic>
#include <format>
#include <memory>
#include <new>
#include <tuple>  // for __ignore_type, ignore
#include <type_traits>

#include "grape/exception.h"
#include "grape/shared_memory.h"

namespace {
//-------------------------------------------------------------------------------------------------
auto shmName(std::string_view name) -> std::string {
  return name.starts_with('/') ? std::string(name) : std::format("/{}", name);
}

//-------------------------------------------------------------------------------------------------
// Aligns 'n' up to the nearest multiple of 'align'
[[nodiscard]] constexpr auto alignUp(std::size_t n, std::size_t align) -> std::size_t {
  return (n + align - 1U) & ~(align - 1U);
}

//=================================================================================================
// Memory layout of the shared memory region:
// [Control | Metadata (optional) | padding (aligns Frames with cache-line) | Frame 0 ... Frame N-1]
//
// control_offset = 0
// metadata_offset = sizeof(Control) [known at compile time]
// frames_offset = alignUp(metadata_offset + metadata_length, cache_line_size)
//=================================================================================================

//=================================================================================================
// Control region. Describes configuration and state of ring buffer
struct Control {
  std::uint64_t write_count{};
  grape::spmcq::Config config;
  std::uint64_t metadata_length{};
  std::uint64_t frames_offset{};
  std::uint64_t magic{};
  std::uint64_t retired{};  //!< Non-zero once replaced by an incompatible ring of the same name
  static constexpr auto MAGIC = 0x00325542434D5053U;  //!< "SPMCBU2\0": layout version 2
};

//-------------------------------------------------------------------------------------------------
/// @return true if an existing region holds a ring that the writer can continue: initialised, not
/// retired, with the same configuration, metadata and layout
auto isCompatible(std::span<const std::byte> shm, const grape::spmcq::Config& config,
                  std::span<const std::byte> metadata, std::size_t frames_offset) -> bool {
  if (shm.size_bytes() < frames_offset + (config.frame_length * config.num_frames)) {
    return false;
  }
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
  const auto* ctrl = reinterpret_cast<const Control*>(shm.data());
  return (ctrl->magic == Control::MAGIC) && (ctrl->retired == 0U) &&
         (ctrl->config.frame_length == config.frame_length) &&
         (ctrl->config.num_frames == config.num_frames) && (ctrl->frames_offset == frames_offset) &&
         (ctrl->metadata_length == metadata.size_bytes()) &&
         std::ranges::equal(shm.subspan(sizeof(Control), metadata.size_bytes()), metadata);
}

static_assert(offsetof(Control, write_count) == 0U);  // ensure alignment for atomic_ref
static_assert(std::is_trivially_copyable_v<Control>);
static_assert(std::atomic_ref<std::uint64_t>::is_always_lock_free);

}  // namespace

namespace grape::spmcq {

//=================================================================================================
struct Writer::Impl : public SharedMemory {
  explicit Impl(SharedMemory shm) : SharedMemory(std::move(shm)) {
  }
};

//-------------------------------------------------------------------------------------------------
auto Writer::create(std::string_view name, const Config& config,
                    std::span<const std::byte> metadata) -> std::expected<Writer, Error> {
  if (config.frame_length < Config::MIN_FRAME_LENGTH) {
    return std::unexpected{ Error{ "Invalid configuration (frame_length)" } };
  }
  if (config.num_frames < Config::MIN_FRAMES) {
    return std::unexpected{ Error{ "Invalid configuration (num_frames)" } };
  }
  const auto data_size = config.frame_length * config.num_frames;

  const auto shm_name = shmName(name);
  const auto control_len = sizeof(Control);
  const auto metadata_len = metadata.size_bytes();
  const auto preamble_len = control_len + metadata_len;
  const auto frames_offset = alignUp(preamble_len, std::hardware_destructive_interference_size);
  const auto shm_len = frames_offset + data_size;

  // The ring outlives its writer, so that readers survive a writer restart. The writer is whoever
  // holds the ring's lock, which the OS releases however the writer exits.
  if (auto existing = SharedMemory::open(shm_name, SharedMemory::Access::ReadWrite)) {
    if (not existing->tryLock()) {
      return std::unexpected{ Error{ std::format("'{}' has a live writer", shm_name) } };
    }
    const auto shm = existing->data();
    if (isCompatible(shm, config, metadata, frames_offset)) {
      // Continue it. A frame being written when the last writer died was never counted, so it
      // was never visible to readers, and is overwritten next.
      // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
      auto* ctrl = reinterpret_cast<Control*>(shm.data());
      auto impl = std::make_unique<Writer::Impl>(std::move(existing.value()));
      return Writer{ std::move(impl), config, shm.subspan(frames_offset, data_size),
                     &ctrl->write_count };
    }
    // Incompatible: replace it. Readers still mapping it learn so from the retired flag.
    if (shm.size_bytes() >= control_len) {
      // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
      auto* ctrl = reinterpret_cast<Control*>(shm.data());
      std::atomic_ref<std::uint64_t>(ctrl->retired).store(1U, std::memory_order_release);
    }
    std::ignore = SharedMemory::remove(shm_name);
  }

  auto maybe_shm = SharedMemory::create(shm_name, shm_len, SharedMemory::Access::ReadWrite);
  if (not maybe_shm) {
    if (SharedMemory::exists(shm_name)) {
      return std::unexpected{ Error{ std::format("'{}' already exists", shm_name) } };
    }
    return std::unexpected{ maybe_shm.error() };
  }
  if (not maybe_shm->tryLock()) {  // another writer opened it in the instant since creation
    return std::unexpected{ Error{ std::format("'{}' has a live writer", shm_name) } };
  }

  // initialise the shared memory region
  auto impl = std::make_unique<Writer::Impl>(std::move(maybe_shm.value()));
  const auto shm = impl->data();

  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
  auto* ctrl = reinterpret_cast<Control*>(shm.data());

  ctrl->magic = 0U;  // Will be set when the region is ready for readers
  ctrl->config = config;
  ctrl->write_count = 0U;
  ctrl->metadata_length = metadata_len;
  ctrl->frames_offset = frames_offset;
  ctrl->retired = 0U;

  // copy metadata into the buffer immediately after the control block
  std::ranges::copy(metadata, shm.subspan(control_len).begin());

  // Mark as ready for readers
  std::atomic_ref<std::uint64_t>(ctrl->magic).store(Control::MAGIC, std::memory_order_release);

  // cache pointers to hot-path data
  auto* const write_count_ptr = &ctrl->write_count;
  const auto frames = shm.subspan(frames_offset, data_size);

  return Writer{ std::move(impl), config, frames, write_count_ptr };
}

//-------------------------------------------------------------------------------------------------
auto Writer::remove(std::string_view name) -> std::expected<void, Error> {
  const auto shm_name = shmName(name);
  const auto shm = SharedMemory::open(shm_name, SharedMemory::Access::ReadOnly);
  if (shm and shm->isLocked()) {
    return std::unexpected{ Error{ std::format("'{}' has a live writer", shm_name) } };
  }
  return SharedMemory::remove(shm_name);
}

//-------------------------------------------------------------------------------------------------
Writer::~Writer() = default;

//-------------------------------------------------------------------------------------------------
// Defined here rather than defaulted in the header, where Impl is incomplete
Writer::Writer(Writer&& other) noexcept = default;
auto Writer::operator=(Writer&& other) noexcept -> Writer& = default;

//-------------------------------------------------------------------------------------------------
Writer::Writer(std::unique_ptr<Impl> impl, const Config& config, std::span<std::byte> frames,
               std::uint64_t* write_count_ptr)
  : impl_{ std::move(impl) }
  , config_{ config }
  , frames_{ frames }
  , write_count_ptr_{ write_count_ptr } {
}

//=================================================================================================
struct Reader::Impl : public SharedMemory {
  explicit Impl(SharedMemory shm) : SharedMemory(std::move(shm)) {
  }
};

//-------------------------------------------------------------------------------------------------
auto Reader::connect(std::string_view name) -> std::expected<Reader, Error> {
  auto maybe_shm = SharedMemory::open(shmName(name), SharedMemory::Access::ReadOnly);
  if (not maybe_shm) {
    return std::unexpected{ maybe_shm.error() };
  }

  if (maybe_shm->data().size_bytes() < sizeof(Control)) {
    return std::unexpected{ Error{ std::format("'{}' has unexpected size (too small)", name) } };
  }

  auto impl = std::make_unique<Reader::Impl>(std::move(maybe_shm.value()));
  const auto shm = impl->data();

  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
  auto* ctrl = reinterpret_cast<Control*>(shm.data());

  const auto magic = std::atomic_ref<std::uint64_t>(ctrl->magic).load(std::memory_order_acquire);
  if (magic != Control::MAGIC) {
    return std::unexpected{ Error{ std::format("'{}' is not ready", name) } };
  }
  const auto& config = ctrl->config;
  const auto frames_len = config.frame_length * config.num_frames;
  const auto expected_size = ctrl->frames_offset + frames_len;
  if (shm.size_bytes() < expected_size) {
    return std::unexpected{ Error{
        std::format("'{}' has unexpected data size (too small)", name),
    } };
  }

  const auto control_len = sizeof(Control);
  if (control_len + ctrl->metadata_length > ctrl->frames_offset) {
    return std::unexpected{ Error{ std::format("'{}' has invalid metadata length", name) } };
  }
  const auto metadata = shm.subspan(control_len, ctrl->metadata_length);

  auto* const write_count_ptr = &ctrl->write_count;
  const auto frames = shm.subspan(ctrl->frames_offset, frames_len);

  return Reader{ std::move(impl), config, metadata, frames, write_count_ptr, &ctrl->retired };
}

//-------------------------------------------------------------------------------------------------
auto Reader::config() const -> Config {
  return config_;
}

//-------------------------------------------------------------------------------------------------
auto Reader::metadata() const -> std::span<const std::byte> {
  return metadata_;
}

//-------------------------------------------------------------------------------------------------
// NOLINTBEGIN(bugprone-easily-swappable-parameters)
Reader::Reader(std::unique_ptr<Impl> impl, const Config& config,
               std::span<const std::byte> metadata, std::span<const std::byte> frames,
               const std::uint64_t* write_count_ptr, const std::uint64_t* retired_ptr)
  // NOLINTEND(bugprone-easily-swappable-parameters)
  : impl_{ std::move(impl) }
  , config_{ config }
  , metadata_{ metadata }
  , frames_{ frames }
  , write_count_ptr_{ write_count_ptr }
  , retired_ptr_{ retired_ptr } {
}

//-------------------------------------------------------------------------------------------------
Reader::~Reader() = default;

//-------------------------------------------------------------------------------------------------
// Defined here rather than defaulted in the header, where Impl is incomplete
Reader::Reader(Reader&& other) noexcept = default;
auto Reader::operator=(Reader&& other) noexcept -> Reader& = default;

//-------------------------------------------------------------------------------------------------
auto Reader::hasWriter() const -> bool {
  return impl_->isLocked();
}

//-------------------------------------------------------------------------------------------------
auto Reader::isRetired() const -> bool {
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-const-cast)
  const auto retired = std::atomic_ref<std::uint64_t>{ *const_cast<std::uint64_t*>(retired_ptr_) };
  return retired.load(std::memory_order_acquire) != 0U;
}

//-------------------------------------------------------------------------------------------------
auto Reader::exists(std::string_view name) -> bool {
  return SharedMemory::exists(shmName(name));
}

}  // namespace grape::spmcq
