//=================================================================================================
// Copyright (C) 2027 GRAPE Contributors
//=================================================================================================

#pragma once

#include <chrono>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "grape/nav_interface/rings.h"
#include "grape/nav_interface/types.h"
#include "grape/realtime/spmcq.h"

namespace grape::nav_interface {

//=================================================================================================
/// Reads the newest state estimate, for displays. The estimator may start, stop and restart at any
/// time.
class EstimateMonitor {
public:
  /// Older estimates are not reported
  static constexpr auto MAX_AGE = std::chrono::milliseconds{ 500 };

  explicit EstimateMonitor(std::string_view ring_name = rings::Ring<Estimate>::NAME)
    : ring_name_{ ring_name } {
  }

  /// Makes system calls while there is no estimator: not for real-time threads
  /// @return The newest estimate, or std::nullopt if there is no recent one
  [[nodiscard]] auto latest() -> std::optional<Estimate> {
    if (!reader_) {
      if (auto reader = rings::connectReader<Estimate>(ring_name_)) {
        reader_ = std::move(reader).value();
      }
    }
    if (reader_) {
      const auto estimate = rings::read<Estimate>(*reader_, spmcq::Reader::Policy::Latest);
      if (estimate) {
        estimate_ = *estimate;
      } else if (estimate.error() == spmcq::Reader::Status::Retired) {
        reader_.reset();
      }
    }
    if (estimate_ && (std::chrono::steady_clock::now() - estimate_->time > MAX_AGE)) {
      estimate_.reset();
    }
    return estimate_;
  }

private:
  std::string ring_name_;
  std::optional<spmcq::Reader> reader_;
  std::optional<Estimate> estimate_;
};

}  // namespace grape::nav_interface
