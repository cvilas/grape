//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include "grape/ekf/types.h"

namespace grape::ekf {

//=================================================================================================
/// Scalar Kalman filter for the offset of a height source from the filter's altitude.
///
/// Height sources disagree by offsets that drift: a barometer reads pressure altitude, which moves
/// with the weather; GNSS reads ellipsoidal height. The main filter treats one source as the height
/// reference and fuses it directly. Every other source z is modelled as z = h + b + ν, and its
/// offset b is tracked here, outside the main state (as in PX4 EKF2). The main filter then fuses
/// z - b with variance R + σ_b².
class HeightBiasEstimator {
public:
  /// @param drift Random walk of the offset (m/√s, ≥ 0)
  constexpr explicit HeightBiasEstimator(double drift) : drift_(drift) {
  }

  /// Sets the offset and its variance (m²)
  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
  constexpr void reset(double bias, double variance) {
    bias_ = bias;
    variance_ = variance;
  }

  /// Grows the offset variance over an interval
  constexpr void predict(Seconds dt) {
    variance_ += drift_ * drift_ * dt.count();
  }

  /// Updates the offset with a measurement of it
  /// @param measured_bias z - h: the source reading minus the filter altitude (m)
  /// @param variance Variance of measured_bias (m²): sensor noise plus filter altitude variance
  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
  constexpr void update(double measured_bias, double variance) {
    const auto gain = variance_ / (variance_ + variance);
    bias_ += gain * (measured_bias - bias_);
    variance_ *= (1. - gain);
  }

  [[nodiscard]] constexpr auto bias() const -> double {
    return bias_;
  }

  [[nodiscard]] constexpr auto variance() const -> double {
    return variance_;
  }

private:
  double drift_;
  double bias_{ 0. };
  double variance_{ 0. };
};

}  // namespace grape::ekf
