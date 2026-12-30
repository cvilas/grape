//=================================================================================================
// Copyright (C) 2025 GRAPE Contributors
//=================================================================================================

#pragma once

#include <chrono>
#include <expected>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "grape/joystick/device_info.h"
#include "grape/joystick/events.h"

namespace grape::joystick {

/// @return List of connected joystick devices
[[nodiscard]] auto enumerate() -> std::vector<std::filesystem::path>;

/// @return Reads hardware information for a specified joystick device, or error message on failure
[[nodiscard]] auto readDeviceInfo(const std::filesystem::path& path)
    -> std::expected<DeviceInfo, std::string>;

//=================================================================================================
/// Joystick interface
///
/// Note that methods of this class are not thread-safe; use in a single-threaded context.
///
/// See examples for usage
class Joystick {
public:
  /// Constructor
  /// @param cb Event callback to trigger on activity
  explicit Joystick(EventCallback&& cb);

  /// Open a specified joystick device
  /// @param device_path Path to joystick device as returned by enumerate()
  /// @return true on success, false on failure (error callback is triggered)
  [[nodiscard]] auto open(const std::filesystem::path& device_path) -> bool;

  /// Close the currently opened joystick device
  void close();

  /// Process events accumulated since the last call to this method. Blocks until at least one event
  /// is available, the timeout expires or a signal arrives. Triggers the registered callback for
  /// each event. If called too infrequently to keep up with events, reports an ErrorEvent followed
  /// by the current state of all controls.
  /// @param timeout Maximum time to wait for an event. If zero, returns immediately. If negative,
  ///                waits indefinitely until an event or a signal arrives.
  /// @return true on successful operation (including timeout with no events).
  ///         false on device error, disconnection, or I/O failure.
  ///         When false is returned, the device should be considered unusable
  ///         and open() must be called again to reinitialize the connection.
  ///         Values reported earlier are stale. Treat all controls as released.
  /// @note The callback function is invoked synchronously for each event during
  ///       this method's execution. Ensure the callback doesn't block for extended
  ///       periods to maintain responsive event processing. If it throws, the remaining events
  ///       are reported by the next call.
  /// @see EventCallback for event handling interface
  [[nodiscard]] auto process(std::chrono::milliseconds timeout) -> bool;

  ~Joystick();
  Joystick(const Joystick&) = delete;
  Joystick(Joystick&&) = delete;
  auto operator=(const Joystick&) = delete;
  auto operator=(Joystick&&) = delete;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_{ nullptr };
};

}  // namespace grape::joystick
