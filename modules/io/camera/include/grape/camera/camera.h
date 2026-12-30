//=================================================================================================
// Copyright (C) 2025 GRAPE Contributors
//=================================================================================================

#pragma once

#include <functional>
#include <memory>
#include <string>

#include "grape/camera/image_frame.h"

namespace grape::camera {

//=================================================================================================
/// Camera image capture interface
class Camera {
public:
  using Callback = std::function<void(const ImageFrame& frame)>;

  struct Config {
    /// Camera name. Partial name (hint) is supported. If unspecified, choose first camera
    std::string camera_name_hint;
  };

  /// Initialise a camera
  /// @param config Camera capture configuration
  /// @param image_callback Callback to trigger on image capture
  Camera(const Config& config, Callback&& image_callback);

  /// Acquire the newest image, if available, and trigger callback (set in the constructor). Older
  /// images that were not acquired in time are dropped
  void acquire();

  ~Camera();
  Camera(const Camera&) = delete;
  Camera(Camera&&) = delete;
  auto operator=(const Camera&) = delete;
  auto operator=(Camera&&) = delete;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}  // namespace grape::camera
