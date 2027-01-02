//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <array>
#include <cstddef>
#include <optional>

#include "grape/compiler_attributes.h"
#include "grape/ekf/types.h"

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
  /// before, including those already removed, by at least min_interval
  constexpr auto push(const Sample& sample, Timestamp::duration min_interval = {}) -> bool {
    if (newest_time_ &&
        (!(sample.time > *newest_time_) || ((sample.time - *newest_time_) < min_interval))) {
      return false;
    }
    newest_time_ = sample.time;
    if (size_ == Capacity) {
      popOldest();
    }
    samples_.at((head_ + size_) % Capacity) = sample;
    ++size_;
    return true;
  }

  /// Removes the oldest sample, if it is at or before `time`
  /// @return The sample removed, if any
  constexpr auto popOldest(Timestamp time = Timestamp::max()) -> std::optional<Sample> {
    if ((size_ == 0UZ) || (samples_.at(head_).time > time)) {
      return std::nullopt;
    }
    const auto sample = samples_.at(head_);
    head_ = (head_ + 1UZ) % Capacity;
    --size_;
    return sample;
  }

  /// Removes every sample at or before `time`
  /// @return The newest of the samples removed, if any
  constexpr auto popUpTo(Timestamp time) -> std::optional<Sample> {
    auto latest = std::optional<Sample>{};
    while (const auto sample = popOldest(time)) {
      latest = sample;
    }
    return latest;
  }

  /// @return Sample i, oldest first. Precondition: i < size()
  [[nodiscard]] constexpr auto at(std::size_t index) const GRAPE_LIFETIMEBOUND -> const Sample& {
    return samples_.at((head_ + index) % Capacity);
  }

  [[nodiscard]] constexpr auto size() const -> std::size_t {
    return size_;
  }

private:
  std::array<Sample, Capacity> samples_{};
  std::size_t head_{ 0UZ };
  std::size_t size_{ 0UZ };
  std::optional<Timestamp> newest_time_;  //!< Of the newest sample ever pushed
};

}  // namespace grape::ekf
