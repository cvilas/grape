//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

#include <SDL3/SDL_pixels.h>
#include <catch2/catch_test_macros.hpp>

#include "capture_clock.h"
#include "frame_check.h"
#include "grape/camera/compressor.h"
#include "grape/camera/decompressor.h"
#include "grape/camera/image_frame.h"

namespace {

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

using grape::camera::ImageFrame;
using grape::camera::pixelBytes;

//-------------------------------------------------------------------------------------------------
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
constexpr auto header(std::uint16_t width, std::uint16_t height, std::uint32_t pitch,
                      std::uint32_t format) -> ImageFrame::Header {
  auto hdr = ImageFrame::Header{};
  hdr.bytes_pitch = pitch;
  hdr.image_spec.size = { .width = width, .height = height };
  hdr.image_spec.pixel_format = format;
  return hdr;
}

static_assert(pixelBytes(header(640, 480, 640, SDL_PIXELFORMAT_NV12)) == 460'800);
static_assert(pixelBytes(header(640, 480, 704, SDL_PIXELFORMAT_YV12)) == 506'880);
static_assert(pixelBytes(header(3, 3, 3, SDL_PIXELFORMAT_NV12)) == 9 + 8);
static_assert(pixelBytes(header(640, 480, 1280, SDL_PIXELFORMAT_P010)) == 921'600);
static_assert(pixelBytes(header(640, 480, 1280, SDL_PIXELFORMAT_YUY2)) == 614'400);
static_assert(pixelBytes(header(640, 480, 1920, SDL_PIXELFORMAT_RGB24)) == 921'600);
static_assert(pixelBytes(header(640, 480, 2560, SDL_PIXELFORMAT_RGBA32)) == 1'228'800);
static_assert(pixelBytes(header(640, 480, 5000, SDL_PIXELFORMAT_MJPG)) == 5000);

static_assert(pixelBytes(header(640, 480, 1919, SDL_PIXELFORMAT_RGB24)) == 0);
static_assert(pixelBytes(header(3, 3, 6, SDL_PIXELFORMAT_YUY2)) == 0);
static_assert(pixelBytes(header(640, 480, 640, SDL_PIXELFORMAT_UNKNOWN)) == 0);
static_assert(pixelBytes(header(640, 480, 9999, SDL_PIXELFORMAT_RGB24 ^ 1U)) == 0);
static_assert(pixelBytes(header(0, 480, 640, SDL_PIXELFORMAT_NV12)) == 0);

//-------------------------------------------------------------------------------------------------
auto compress(const ImageFrame& frame) -> std::vector<std::byte> {
  auto result = std::vector<std::byte>{};
  auto compressor = grape::camera::Compressor(
      1, [&](auto bytes, const auto&) { result.assign(bytes.begin(), bytes.end()); });
  return compressor.compress(frame) ? result : std::vector<std::byte>{};
}

//-------------------------------------------------------------------------------------------------
auto decompresses(std::span<const std::byte> bytes) -> bool {
  auto is_called = false;
  auto decompressor = grape::camera::Decompressor([&](const auto&) { is_called = true; });
  const auto ok = decompressor.decompress(bytes);
  CHECK(ok == is_called);
  return ok;
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Compression round trip preserves the image", "[camera]") {
  auto pixels = std::vector<std::byte>(256UZ * 64UZ);
  std::ranges::generate(pixels, [val = 0U] mutable { return static_cast<std::byte>(val++ * 7U); });
  const auto src =
      ImageFrame{ .header = header(64, 64, 256, SDL_PIXELFORMAT_RGBA32), .pixels = pixels };

  auto is_called = false;
  auto decompressor = grape::camera::Decompressor([&](const auto& dst) {
    is_called = true;
    CHECK(dst.header.bytes_pitch == src.header.bytes_pitch);
    CHECK(dst.header.image_spec == src.header.image_spec);
    CHECK(std::ranges::equal(dst.pixels, src.pixels));
  });
  CHECK(decompressor.decompress(compress(src)));
  CHECK(is_called);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Blank image, which has the highest compression ratio, is accepted", "[camera]") {
  auto pixels = std::vector<std::byte>(1920UZ * 1080UZ * 3UZ);
  const auto hdr = header(1920, 1080, 5760, SDL_PIXELFORMAT_RGB24);
  CHECK(decompresses(compress({ .header = hdr, .pixels = pixels })));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Compressor rejects incomplete image", "[camera]") {
  auto pixels = std::vector<std::byte>(10);
  const auto hdr = header(640, 480, 1920, SDL_PIXELFORMAT_RGB24);
  CHECK(compress({ .header = hdr, .pixels = pixels }).empty());
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Decompressor rejects corrupt data", "[camera]") {
  auto pixels = std::vector<std::byte>(64UZ * 96UZ);
  const auto good =
      compress({ .header = header(64, 64, 64, SDL_PIXELFORMAT_NV12), .pixels = pixels });
  REQUIRE(decompresses(good));

  // truncated at any point
  for (auto size = 0UZ; size < good.size(); ++size) {
    CAPTURE(size);
    CHECK_FALSE(decompresses(std::span{ good }.first(size)));
  }

  // header claims other dimensions
  for (const auto& bad_header : {
           header(32, 32, 32, SDL_PIXELFORMAT_NV12),
           header(66, 64, 66, SDL_PIXELFORMAT_NV12),
           header(65535, 65535, 65535, SDL_PIXELFORMAT_NV12),
       }) {
    auto bad = good;
    std::memcpy(bad.data(), &bad_header, sizeof(bad_header));
    CHECK_FALSE(decompresses(bad));
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Capture time does not depend on how long a frame takes to arrive", "[camera]") {
  using namespace std::chrono_literals;
  static constexpr auto PERIOD = 20ms;
  static constexpr auto DRIVER_OFFSET = 1234ms;
  static constexpr auto MIN_DELAY = 1ms;
  const auto start = grape::WallClock::now();

  auto clock = grape::camera::CaptureClock{};
  const auto capture_time_error = [&](int index, std::chrono::nanoseconds delay) {
    const auto captured = index * PERIOD;
    const auto now = captured + delay;
    return clock.toWallTime(captured + DRIVER_OFFSET, now, start + now) - (start + captured);
  };

  CHECK(capture_time_error(0, 7ms) == 7ms);  // nothing to compare with yet
  CHECK(capture_time_error(1, MIN_DELAY) == MIN_DELAY);
  CHECK(capture_time_error(2, 15ms) == MIN_DELAY);
  CHECK(capture_time_error(1000, 4ms) == MIN_DELAY);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Incomplete image is not saved", "[camera]") {
  auto pixels = std::vector<std::byte>(10);
  const auto hdr = header(640, 480, 1920, SDL_PIXELFORMAT_RGB24);
  CHECK_FALSE(grape::camera::save({ .header = hdr, .pixels = pixels }, "/dev/null"));
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
