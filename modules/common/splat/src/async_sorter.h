//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stop_token>
#include <thread>
#include <vector>

#include "grape/splat/depth_sort.h"
#include "grape/splat/math.h"

namespace grape::splat {

//=================================================================================================
/// Runs a DepthSorter on a worker thread.
///
/// Sorting a million splats takes longer than a frame. Doing it on the render thread would make
/// interaction stutter, so the renderer instead asks for a sort whenever the camera moves and keeps
/// drawing with the most recent completed order until a new one arrives. Requests that arrive
/// while a sort is in progress replace each other: only the latest view matters.
class AsyncSorter {
public:
  using ResultCallback = std::function<void()>;

  /// @param positions Splat centres
  /// @param on_result Called on the worker thread whenever a new result is ready
  AsyncSorter(std::shared_ptr<const std::vector<Vec3>> positions, ResultCallback&& on_result);

  /// Request sorting for the given view. Supersedes any pending request.
  /// @param view World-to-camera transform
  void request(const Mat4& view);

  /// @return true if a new result is ready to take
  [[nodiscard]] auto hasResult() const -> bool;

  /// If a new result is ready, pass it to `use`. The order is valid only during the call.
  /// @param use Receives splat indices in back-to-front order
  void take(const std::function<void(std::span<const std::uint32_t>)>& use);

  ~AsyncSorter() = default;
  AsyncSorter(const AsyncSorter&) = delete;
  AsyncSorter(AsyncSorter&&) = delete;
  auto operator=(const AsyncSorter&) = delete;
  auto operator=(AsyncSorter&&) = delete;

private:
  void run(const std::stop_token& stop);

  /// State shared between the render and sort threads
  struct Shared {
    mutable std::mutex mutex;
    std::condition_variable_any cond;
    std::optional<Mat4> pending;
    std::vector<std::uint32_t> result;
    bool has_result{ false };
  };

  std::shared_ptr<const std::vector<Vec3>> positions_;
  ResultCallback on_result_;
  DepthSorter sorter_;                  // Used by the worker thread only
  std::vector<std::uint32_t> working_;  // Worker's order, swapped with Shared::result when done
  std::unique_ptr<Shared> shared_{ std::make_unique<Shared>() };
  std::jthread worker_;  // NOTE: Declared last so it is stopped before other members are destroyed
};

}  // namespace grape::splat
