//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/realtime/spmcq.h"

#include <algorithm>  // for copy
#include <atomic>
#include <format>
#include <limits>
#include <optional>
#include <string>
#include <tuple>
#include <utility>  // for move

#include "grape/utils/cpu.h"

namespace {
//-------------------------------------------------------------------------------------------------
auto shmName(std::string_view name) -> std::string {
  return std::format("/{}_spmcq", name);
}

//-------------------------------------------------------------------------------------------------
// Aligns 'n' up to the nearest multiple of 'align'
[[nodiscard]] constexpr auto alignUp(std::size_t n, std::size_t align) -> std::size_t {
  return (n + align - 1U) & ~(align - 1U);
}

//=================================================================================================
// Start of the shared memory region. All zeros is a valid initial state
//
// Layout: [Control | metadata | padding to a cache line | frame 0 ... frame N-1]
struct Control {
  enum class State : std::uint8_t { Unready, Ready, Retired };
  std::atomic<std::uint64_t> write_count;
  std::atomic<State> state;
  grape::spmcq::Config config;
  std::size_t metadata_length;
};

static_assert(std::atomic<std::uint64_t>::is_always_lock_free);

//-------------------------------------------------------------------------------------------------
/// @return size of the shared memory region, or nothing if the configuration is invalid or the
/// region would be too big to address
constexpr auto sizeOf(const grape::spmcq::Config& config, std::size_t metadata_length)
    -> std::optional<std::size_t> {
  using grape::spmcq::Config;
  constexpr auto MAX_SIZE = std::size_t{ std::numeric_limits<std::ptrdiff_t>::max() };
  if ((config.frame_length < Config::MIN_FRAME_LENGTH) or
      (config.num_frames < Config::MIN_FRAMES) or (metadata_length > MAX_SIZE / 2U)) {
    return std::nullopt;
  }
  const auto frames_offset = alignUp(sizeof(Control) + metadata_length, grape::CACHE_LINE_SIZE);
  if (config.frame_length > (MAX_SIZE - frames_offset) / config.num_frames) {
    return std::nullopt;
  }
  return frames_offset + (config.frame_length * config.num_frames);
}

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)
static_assert(sizeOf({ .frame_length = 8U, .num_frames = 4U }, 1U) == grape::CACHE_LINE_SIZE + 32U);
static_assert(not sizeOf({ .frame_length = 0U, .num_frames = 2U }, 0U));
static_assert(not sizeOf({ .frame_length = 1U, .num_frames = 1U }, 0U));
static_assert(not sizeOf({ .frame_length = 1UZ << 33U, .num_frames = 1UZ << 31U }, 0U));  // 2^64
// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

//-------------------------------------------------------------------------------------------------
auto controlOf(const grape::SharedMemory& ring) -> Control& {
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
  return *reinterpret_cast<Control*>(ring.data().data());
}

//-------------------------------------------------------------------------------------------------
/// Removes a ring, and tells its readers that it will receive no more frames
/// @note Safe if smaller than Control, as memory is mapped in whole pages
auto retire(grape::SharedMemory& ring) -> std::expected<void, grape::Error> {
  controlOf(ring).state.store(Control::State::Retired, std::memory_order_release);
  return ring.unlink();
}

}  // namespace

namespace grape::spmcq {

//-------------------------------------------------------------------------------------------------
auto Writer::create(std::string_view name, const Config& config,
                    std::span<const std::byte> metadata) -> std::expected<Writer, Error> {
  const auto size = sizeOf(config, metadata.size_bytes());
  if (not size) {
    return std::unexpected{ Error{ "Invalid configuration" } };
  }

  while (true) {
    auto ring = SharedMemory::own(shmName(name), *size);
    if (not ring) {
      return std::unexpected{ Error{ "'", name, "': ", ring.error().message() } };
    }
    auto& ctrl = controlOf(*ring);
    if ((ring->data().size_bytes() == *size) and (ctrl.state.load() == Control::State::Unready)) {
      ctrl.config = config;
      ctrl.metadata_length = metadata.size_bytes();
      std::ranges::copy(metadata, ring->data().subspan(sizeof(Control)).begin());
      ctrl.state.store(Control::State::Ready, std::memory_order_release);
      return Writer{ std::move(*ring) };
    }
    // Left by a writer that crashed. Replace it
    if (const auto retired = retire(*ring); not retired) {
      return std::unexpected{ retired.error() };
    }
  }
}

//-------------------------------------------------------------------------------------------------
Writer::Writer(SharedMemory shm)
  : shm_{ std::move(shm) }
  , config_{ controlOf(shm_).config }
  , frames_{ shm_.data().last(config_.frame_length * config_.num_frames) }
  , shared_write_count_{ &controlOf(shm_).write_count } {
}

//-------------------------------------------------------------------------------------------------
Writer::~Writer() {
  if (not shm_.data().empty()) {  // not moved from
    std::ignore = retire(shm_);   // fails only if something else removed its name
  }
}

//-------------------------------------------------------------------------------------------------
auto Reader::connect(std::string_view name) -> std::expected<Reader, Error> {
  auto ring = SharedMemory::open(shmName(name), SharedMemory::Access::ReadOnly);
  if (not ring) {
    return std::unexpected{ Error{ "'", name, "': ", ring.error().message() } };
  }
  if (ring->data().size_bytes() < sizeof(Control)) {
    return std::unexpected{ Error{ "'", name, "' has unexpected size" } };
  }
  const auto& ctrl = controlOf(*ring);
  if (ctrl.state.load(std::memory_order_acquire) != Control::State::Ready) {
    return std::unexpected{ Error{ "'", name, "' is not ready" } };
  }
  if (ring->data().size_bytes() != sizeOf(ctrl.config, ctrl.metadata_length)) {
    return std::unexpected{ Error{ "'", name, "' has unexpected size" } };
  }
  return Reader{ std::move(*ring) };
}

//-------------------------------------------------------------------------------------------------
Reader::Reader(SharedMemory shm)
  : shm_{ std::move(shm) }
  , config_{ controlOf(shm_).config }
  , frames_{ shm_.data().last(config_.frame_length * config_.num_frames) }
  , shared_write_count_{ &controlOf(shm_).write_count } {
}

//-------------------------------------------------------------------------------------------------
auto Reader::config() const -> Config {
  return config_;
}

//-------------------------------------------------------------------------------------------------
auto Reader::metadata() const -> std::span<const std::byte> {
  return shm_.data().subspan(sizeof(Control), controlOf(shm_).metadata_length);
}

//-------------------------------------------------------------------------------------------------
auto Reader::hasWriter() const -> bool {
  return shm_.isLocked();
}

//-------------------------------------------------------------------------------------------------
auto Reader::statusWhenDrained() const -> Status {
  const auto& ctrl = controlOf(shm_);
  if (ctrl.state.load(std::memory_order_acquire) != Control::State::Retired) {
    return Status::Empty;
  }
  // A last frame may have come since write_count was loaded. If so, the next visit() reads it
  return (ctrl.write_count.load() == read_count_) ? Status::Retired : Status::Empty;
}

}  // namespace grape::spmcq
