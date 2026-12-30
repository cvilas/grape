//=================================================================================================
// Copyright (C) 2025 GRAPE Contributors
//=================================================================================================

#include "grape/joystick/joystick.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>  // for fputs, stderr
#include <exception>
#include <format>
#include <span>
#include <string_view>
#include <system_error>
#include <tuple>    // for ignore
#include <utility>  // for move

#include <fcntl.h>  // for O_RDONLY, open, O_NONBLOCK
#include <linux/input.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/time.h>  // for timeval
#include <unistd.h>    // for close, read

#include "evdev.h"
#include "grape/joystick/controls.h"
#include "grape/scope_guard.h"
#include "grape/wall_clock.h"

namespace {

//-------------------------------------------------------------------------------------------------
auto toTimePoint(const timeval& tv) -> grape::WallClock::TimePoint {
  const auto dur = std::chrono::duration_cast<grape::WallClock::Duration>(
      std::chrono::seconds(tv.tv_sec) + std::chrono::microseconds(tv.tv_usec));
  return grape::WallClock::TimePoint{ dur };
}

//-------------------------------------------------------------------------------------------------
/// @return Description of a failed system call. Call immediately after the failure
auto describeError(std::string_view what) -> std::string {
  const auto err = std::error_code(errno, std::system_category());
  return std::format("{}: {}", what, err.message());
}

}  // namespace

namespace grape::joystick {

//-------------------------------------------------------------------------------------------------
auto enumerate() -> std::vector<std::filesystem::path> {
  auto devices = std::vector<std::filesystem::path>();
  auto ec = std::error_code{};  // the directory is absent if there are no devices
  for (const auto& entry : std::filesystem::directory_iterator("/dev/input/by-path", ec)) {
    const auto name = entry.path().filename().string();
    // A device can have more than one path
    const auto is_same = [&entry](const auto& other) {
      auto err = std::error_code{};
      return std::filesystem::equivalent(entry.path(), other, err);
    };
    if (name.contains("joystick") and name.contains("event") and
        std::ranges::none_of(devices, is_same)) {
      devices.push_back(entry.path());
    }
  }
  return devices;
}

//-------------------------------------------------------------------------------------------------
auto readDeviceInfo(const std::filesystem::path& path) -> std::expected<DeviceInfo, std::string> {
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
  const auto fd = ::open(path.c_str(), O_RDONLY);
  if (fd < 0) {
    return std::unexpected{ describeError("Cannot open device") };
  }

  const auto guard = ScopeGuard([fd] noexcept -> void { ::close(fd); });

  constexpr auto MAX_NAME_LEN = 256U;
  std::array<char, MAX_NAME_LEN> name = { 0 };
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
  if (::ioctl(fd, EVIOCGNAME(MAX_NAME_LEN), name.data()) < 0) {
    return std::unexpected{ describeError("Cannot get device name") };
  }

  auto native_device_id = input_id{};
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
  if (::ioctl(fd, EVIOCGID, &native_device_id) != 0) {
    return std::unexpected{ describeError("Cannot get device ID") };
  }

  return DeviceInfo{
    .name = name.data(),
    .path = path,
    .bus_type = native_device_id.bustype,
    .vendor_id = native_device_id.vendor,
    .product_id = native_device_id.product,
    .hw_version = native_device_id.version,
  };
}

//=================================================================================================
struct Joystick::Impl {
  static constexpr auto INVALID_FD = -1;
  static constexpr auto MAX_EVENTS_PER_READ = 64U;
  int fd{ INVALID_FD };
  std::array<AxisScale, ABS_CNT> scales{};
  std::array<input_event, MAX_EVENTS_PER_READ> events{};
  std::span<const input_event> pending;  //!< Events read but not reported yet
  EventCallback callback;

  /// Reads events from the device. Blocks until events are available or the timeout expires
  /// @return false on error
  [[nodiscard]] auto readEvents(std::chrono::milliseconds timeout) -> bool;

  /// Reports an error
  /// @return false, for the caller to return
  [[nodiscard]] auto fail(std::string message) const -> bool;

  /// Reports the state of all controls
  /// @return false on error
  [[nodiscard]] auto reportState() -> bool;
};

//-------------------------------------------------------------------------------------------------
auto Joystick::Impl::fail(std::string message) const -> bool {
  callback(ErrorEvent{ .timestamp = WallClock::now(), .message = std::move(message) });
  return false;
}

//-------------------------------------------------------------------------------------------------
auto Joystick::Impl::reportState() -> bool {
  const auto now = WallClock::now();

  // NOLINTBEGIN(cppcoreguidelines-pro-type-vararg)
  auto buttons = BitSet<KEY_CNT>{};
  if (::ioctl(fd, EVIOCGBIT(EV_KEY, buttons.length()), buttons.data()) < 0) {
    return fail(describeError("Unable to read button map"));
  }
  auto pressed = BitSet<KEY_CNT>{};
  if (::ioctl(fd, EVIOCGKEY(pressed.length()), pressed.data()) < 0) {
    return fail(describeError("Unable to read buttons"));
  }
  auto axes = BitSet<ABS_CNT>{};
  if (::ioctl(fd, EVIOCGBIT(EV_ABS, axes.length()), axes.data()) < 0) {
    return fail(describeError("Unable to read axes map"));
  }

  for (auto code = std::uint16_t{ 0 }; code < KEY_CNT; ++code) {
    if (buttons.check(code)) {
      callback(ButtonEvent{
          .timestamp = now,
          .id = toButtonId(code),
          .code = code,
          .pressed = pressed.check(code),
      });
    }
  }

  for (auto code = std::uint16_t{ 0 }; code < ABS_CNT; ++code) {
    if (axes.check(code)) {
      auto info = input_absinfo{};
      if (::ioctl(fd, EVIOCGABS(code), &info) < 0) {
        return fail(describeError(std::format("Unable to read axis {}", code)));
      }
      auto& scale = scales.at(code);
      scale = AxisScale(info.minimum, info.maximum);
      callback(AxisEvent{
          .timestamp = now,
          .id = toAxisId(code),
          .code = code,
          .value = scale(info.value),
      });
    }
  }
  // NOLINTEND(cppcoreguidelines-pro-type-vararg)
  return true;
}

//-------------------------------------------------------------------------------------------------
auto Joystick::Impl::readEvents(std::chrono::milliseconds timeout) -> bool {
  auto pfd = pollfd{ .fd = fd, .events = POLLIN, .revents = 0 };
  const auto num_ready = ::poll(&pfd, 1, static_cast<int>(timeout.count()));
  if (num_ready < 0) {
    return (errno == EINTR) or fail(describeError("Cannot wait for events"));
  }
  if (num_ready == 0) {
    return true;  // no pending events
  }
  if (pfd.revents != POLLIN) {
    return fail("Device error or hang-up");
  }

  const auto bytes_read = ::read(fd, events.data(), sizeof(events));
  if (bytes_read < 0) {
    return (errno == EAGAIN) or (errno == EINTR) or fail(describeError("Read failed"));
  }
  pending = std::span{ events }.first(static_cast<std::size_t>(bytes_read) / sizeof(input_event));
  return true;
}

//-------------------------------------------------------------------------------------------------
Joystick::Joystick(EventCallback&& cb) : impl_(std::make_unique<Impl>()) {
  impl_->callback = std::move(cb);
}

//-------------------------------------------------------------------------------------------------
Joystick::~Joystick() {
  try {
    close();
  } catch (const std::exception& ex) {
    (void)std::fputs(ex.what(), stderr);
  }
}

//-------------------------------------------------------------------------------------------------
auto Joystick::open(const std::filesystem::path& device_path) -> bool {
  close();

  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
  const auto fd = ::open(device_path.c_str(), O_RDONLY | O_NONBLOCK);
  if (fd < 0) {
    return impl_->fail(describeError("Cannot open device"));
  }

  // Get exclusive access to device avoids missing or duplicate events
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
  if (::ioctl(fd, EVIOCGRAB, 1) < 0) {
    auto message = describeError("Cannot get exclusive access");
    ::close(fd);
    return impl_->fail(std::move(message));
  }

  impl_->fd = fd;
  impl_->callback(ConnectionEvent{ .timestamp = WallClock::now(), .is_connected = true });
  return impl_->reportState();
}

//-------------------------------------------------------------------------------------------------
void Joystick::close() {
  if (impl_->fd == Impl::INVALID_FD) {
    return;
  }
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
  std::ignore = ::ioctl(impl_->fd, EVIOCGRAB, 0);
  ::close(impl_->fd);
  impl_->fd = Impl::INVALID_FD;
  impl_->pending = {};
  impl_->callback(ConnectionEvent{ .timestamp = WallClock::now(), .is_connected = false });
}

//-------------------------------------------------------------------------------------------------
auto Joystick::process(std::chrono::milliseconds timeout) -> bool {
  if (impl_->fd == Impl::INVALID_FD) {
    return impl_->fail("Device not open");
  }
  if (impl_->pending.empty() and not impl_->readEvents(timeout)) {
    return false;
  }

  auto is_ok = true;
  drain(impl_->pending, [this, &is_ok](const input_event& ev) {
    if ((ev.type == EV_SYN) and (ev.code == SYN_DROPPED)) {
      // Events were not read fast enough and the kernel discarded some. The events that follow were
      // generated before now, so reading the current state makes up for them as well.
      impl_->pending = {};
      std::ignore = impl_->fail("Events dropped");
      is_ok = impl_->reportState();
    } else if (ev.type == EV_ABS) {
      impl_->callback(AxisEvent{
          .timestamp = toTimePoint(ev.time),
          .id = toAxisId(ev.code),
          .code = ev.code,
          .value = impl_->scales.at(ev.code)(ev.value),
      });
    } else if (ev.type == EV_KEY) {
      impl_->callback(ButtonEvent{
          .timestamp = toTimePoint(ev.time),
          .id = toButtonId(ev.code),
          .code = ev.code,
          .pressed = (ev.value != 0),
      });
    }
  });
  return is_ok;
}

}  // namespace grape::joystick
