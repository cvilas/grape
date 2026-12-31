//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/rpi/sense_hat/display.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>

#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "grape/exception.h"

namespace grape::rpi::sense_hat {

namespace {

//-------------------------------------------------------------------------------------------------
/// @return Path to the framebuffer device (eg: /dev/fb1) owned by the LED matrix driver
auto findFramebuffer() -> std::filesystem::path {
  static constexpr auto FB_SYS_PATH = "/sys/class/graphics";
  static constexpr auto FB_NAME = "RPi-Sense FB";

  for (const auto& entry : std::filesystem::directory_iterator(FB_SYS_PATH)) {
    auto name = std::string{};
    std::getline(std::ifstream(entry.path() / "name"), name);
    if (name.contains(FB_NAME)) {
      return "/dev" / entry.path().filename();
    }
  }
  panic<Exception>("Sense HAT framebuffer not found");
}

//-------------------------------------------------------------------------------------------------
auto mapFramebuffer() -> std::span<Display::RGB565, Display::NUM_PIXELS> {
  static constexpr auto FB_BYTES = Display::NUM_PIXELS * sizeof(Display::RGB565);
  const auto dev = findFramebuffer();
  const auto fd = ::open(dev.c_str(), O_RDWR);  // NOLINT(cppcoreguidelines-pro-type-vararg)
  if (fd < 0) {
    panic<Exception>(std::format("Cannot open framebuffer device '{}'", dev.string()));
  }
  auto* const fb = ::mmap(nullptr, FB_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  ::close(fd);
  if (fb == MAP_FAILED) {  // NOLINT(cppcoreguidelines-pro-type-cstyle-cast)
    panic<Exception>(std::format("Failed to mmap framebuffer '{}'", dev.string()));
  }
  return std::span<Display::RGB565, Display::NUM_PIXELS>(static_cast<Display::RGB565*>(fb),
                                                         Display::NUM_PIXELS);
}

}  // namespace

//-------------------------------------------------------------------------------------------------
Display::Display() : frame_buf_(mapFramebuffer()) {
}

//-------------------------------------------------------------------------------------------------
Display::~Display() {
  ::munmap(frame_buf_.data(), frame_buf_.size_bytes());
}

//-------------------------------------------------------------------------------------------------
void Display::clear() {
  std::ranges::fill(frame_buf_, RGB565{});
}

//-------------------------------------------------------------------------------------------------
void Display::set(const Coordinate& coord, const RGB565& color) {
  frame_buf_.at((coord.y * WIDTH) + coord.x) = color;
}

//-------------------------------------------------------------------------------------------------
void Display::set(std::span<const RGB565, NUM_PIXELS> colors) {
  std::ranges::copy(colors, frame_buf_.begin());
}

}  // namespace grape::rpi::sense_hat
