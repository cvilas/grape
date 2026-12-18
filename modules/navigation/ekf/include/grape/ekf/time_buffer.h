//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <array>
#include <cstddef>
#include <optional>

#include "grape/ekf/types.h"
#include "grape/utils/attributes.h"

namespace grape::ekf {

//=================================================================================================
/// Fixed-capacity buffer of time-stamped samples in increasing time order. Allocation free.
///
/// The estimator holds each sensor's samples here until the fusion time horizon catches up with
/// them (docs/design.md). When full, a push discards the oldest sample.
///
/// @tparam Sample Has a `time` member of type Timestamp
/// @tparam Capacity Maximum number of samples (> 0)
template <typename Sample, std::size_t Capacity>
  requires(Capacity > 0UZ)
class TimeBuffer {
public:
  /// Appends a sample.
  /// @param min_interval Discards a sample less than this after the last one accepted: a source
  /// faster than its consumer then takes no more of the buffer than it needs
  /// @return false, and the sample is discarded, unless it is newer than every sample accepted
  /// since construction or clear(), including those already removed, by at least min_interval
  auto push(const Sample& sample, Timestamp::duration min_interval = {}) -> bool {
    if (newest_time_ &&
        (!(sample.time > *newest_time_) || ((sample.time - *newest_time_) < min_interval))) {
      return false;
    }
    newest_time_ = sample.time;
    if (size_ == Capacity) {
      static_cast<void>(popOldest());
    }
    samples_.at((head_ + size_) % Capacity) = sample;
    ++size_;
    return true;
  }

  /// Removes the oldest sample
  /// @return The oldest sample, or std::nullopt if empty
  auto popOldest() -> std::optional<Sample> {
    if (size_ == 0UZ) {
      return std::nullopt;
    }
    const auto sample = samples_.at(head_);
    head_ = (head_ + 1UZ) % Capacity;
    --size_;
    return sample;
  }

  /// Removes every sample at or before `time`
  /// @return The newest of the removed samples, or std::nullopt if none was at or before `time`
  auto popUpTo(Timestamp time) -> std::optional<Sample> {
    auto latest = std::optional<Sample>{};
    while ((size_ > 0UZ) && (samples_.at(head_).time <= time)) {
      latest = popOldest();
    }
    return latest;
  }

  /// @return Sample i, oldest first. Precondition: i < size()
  [[nodiscard]] auto at(std::size_t index) const GRAPE_LIFETIMEBOUND -> const Sample& {
    return samples_.at((head_ + index) % Capacity);
  }

  /// @return Newest sample. Precondition: not empty
  [[nodiscard]] auto newest() const GRAPE_LIFETIMEBOUND -> const Sample& {
    return at(size_ - 1UZ);
  }

  [[nodiscard]] auto size() const -> std::size_t {
    return size_;
  }

  [[nodiscard]] auto full() const -> bool {
    return size_ == Capacity;
  }

  void clear() {
    head_ = 0UZ;
    size_ = 0UZ;
    newest_time_.reset();
  }

private:
  std::array<Sample, Capacity> samples_{};
  std::size_t head_{ 0UZ };
  std::size_t size_{ 0UZ };
  std::optional<Timestamp> newest_time_;  //!< Of the newest sample ever pushed
};

}  // namespace grape::ekf
