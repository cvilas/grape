//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <expected>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#include "grape/error.h"
#include "grape/nav_interface/types.h"
#include "grape/realtime/spmcq.h"

//=================================================================================================
// Shared-memory rings (grape::spmcq) that carry samples from sensor drivers to the estimator, and
// estimates from it, between processes. One ring per frame type: its writer (a driver, or the
// estimator node) creates and owns it; any number of processes read it. A frame is the structure's
// bytes, so frame types must be trivially copyable, and readers check the writer's format tag.
//=================================================================================================

namespace grape::nav_interface::rings {

/// Bump when the layout of any frame type changes
inline constexpr auto FORMAT_VERSION = 1;

/// Frames are copied as raw bytes
template <typename T>
concept Frame = std::is_trivially_copyable_v<T>;

/// Ring name and capacity, per frame type. Capacities hold over a second of data at typical rates,
/// so that a reader stalled for less than that loses nothing.
template <Frame T>
struct Ring;

template <>
struct Ring<ImuSample> {
  static constexpr std::string_view NAME = "nav_imu";
  static constexpr std::size_t FRAMES = 1024;
};

template <>
struct Ring<GnssSample> {
  static constexpr std::string_view NAME = "nav_gnss";
  static constexpr std::size_t FRAMES = 32;
};

template <>
struct Ring<GnssHeadingSample> {
  static constexpr std::string_view NAME = "nav_gnss_heading";
  static constexpr std::size_t FRAMES = 32;
};

template <>
struct Ring<BaroSample> {
  static constexpr std::string_view NAME = "nav_baro";
  static constexpr std::size_t FRAMES = 128;
};

template <>
struct Ring<MagSample> {
  static constexpr std::string_view NAME = "nav_mag";
  static constexpr std::size_t FRAMES = 128;
};

template <>
struct Ring<Estimate> {
  static constexpr std::string_view NAME = "nav_estimate";
  static constexpr std::size_t FRAMES = 1024;
};

//-------------------------------------------------------------------------------------------------
/// @return Tag that identifies the frame format: frame type, size and version
template <Frame T>
auto formatTag() -> std::string {
  return std::format("{}/{}/v{}", Ring<T>::NAME, sizeof(T), FORMAT_VERSION);
}

//-------------------------------------------------------------------------------------------------
/// Creates the ring for frame type T. Fails if another writer is running.
/// @param name Ring name; the default unless running more than one ring of a type
template <Frame T>
auto createWriter(std::string_view name = Ring<T>::NAME) -> std::expected<spmcq::Writer, Error> {
  const auto tag = formatTag<T>();
  return spmcq::Writer::create(name, { .frame_length = sizeof(T), .num_frames = Ring<T>::FRAMES },
                               std::as_bytes(std::span{ tag }));
}

//-------------------------------------------------------------------------------------------------
/// Checks that a connected ring carries frames of type T: its tag, and its frame length, which
/// read() relies on whatever the tag says
/// @return The reader, or an error if the ring carries another format
template <Frame T>
auto checkFormat(spmcq::Reader&& reader, std::string_view name = Ring<T>::NAME)
    -> std::expected<spmcq::Reader, Error> {
  const auto tag = formatTag<T>();
  if (!std::ranges::equal(reader.metadata(), std::as_bytes(std::span{ tag })) ||
      (reader.config().frame_length != sizeof(T))) {
    return std::unexpected(Error{ "'", name, "' carries another format than ", tag });
  }
  return std::move(reader);
}

//-------------------------------------------------------------------------------------------------
/// Connects to the ring for frame type T
/// @return A reader, or an error if the ring does not exist, is not ready, or carries another
/// format
template <Frame T>
auto connectReader(std::string_view name = Ring<T>::NAME) -> std::expected<spmcq::Reader, Error> {
  return spmcq::Reader::connect(name).and_then(
      [name](spmcq::Reader&& reader) { return checkFormat<T>(std::move(reader), name); });
}

//-------------------------------------------------------------------------------------------------
/// Writes a frame. Never blocks: a reader that falls behind by a whole ring loses frames.
template <Frame T>
void write(spmcq::Writer& writer, const T& frame) {
  writer.visit([&frame](std::span<std::byte> bytes) -> bool {
    std::memcpy(bytes.data(), &frame, sizeof(T));
    return true;
  });
}

//-------------------------------------------------------------------------------------------------
/// Reads the next unread frame
/// @return The frame, or Status::Empty if there is none, or Status::Dropped if the writer lapped
/// the reader: frames were lost, and the reader skipped to the newest, or Status::Retired if the
/// writer exited or restarted: connect again
template <Frame T>
auto read(spmcq::Reader& reader, spmcq::Reader::Policy policy = spmcq::Reader::Policy::Next)
    -> std::expected<T, spmcq::Reader::Status> {
  auto frame = T{};
  const auto status = reader.visit(
      [&frame](std::span<const std::byte> bytes) -> bool {
        std::memcpy(&frame, bytes.data(), sizeof(T));
        return true;
      },
      policy);
  if (status != spmcq::Reader::Status::Ok) {
    return std::unexpected(status);
  }
  return frame;
}

}  // namespace grape::nav_interface::rings
