//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/ekf/height_bias_estimator.h"

namespace grape::ekf {

//-------------------------------------------------------------------------------------------------
HeightBiasEstimator::HeightBiasEstimator(double drift) : drift_(drift) {
}

//-------------------------------------------------------------------------------------------------
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void HeightBiasEstimator::reset(double bias, double variance) {
  bias_ = bias;
  variance_ = variance;
}

//-------------------------------------------------------------------------------------------------
void HeightBiasEstimator::predict(Seconds dt) {
  variance_ += drift_ * drift_ * dt.count();
}

//-------------------------------------------------------------------------------------------------
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void HeightBiasEstimator::update(double measured_bias, double variance) {
  const auto gain = variance_ / (variance_ + variance);
  bias_ += gain * (measured_bias - bias_);
  variance_ *= (1. - gain);
}

}  // namespace grape::ekf
