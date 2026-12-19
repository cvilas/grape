//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/ekf/estimator.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <initializer_list>
#include <limits>

#include "grape/ekf/geodesy.h"
#include "grape/ekf/observation_models.h"
#include "grape/ekf/propagation.h"

namespace grape::ekf {

namespace {

//-------------------------------------------------------------------------------------------------
constexpr auto square(double value) -> double {
  return value * value;
}

//-------------------------------------------------------------------------------------------------
/// @return Sample with its time moved back by the sensor's delay: the time it was valid
template <typename Sample>
auto delayed(Sample sample, Seconds delay) -> Sample {
  sample.time -= std::chrono::duration_cast<Timestamp::duration>(delay);
  return sample;
}

//-------------------------------------------------------------------------------------------------
/// Every value of a sample must be finite: one NaN would spread through the whole state
auto isFinite(const Vec3& vec) -> bool {
  return linalg::detail::isFinite(vec);
}

auto isFinite(const Geodetic& pos) -> bool {
  return std::isfinite(pos.latitude) && std::isfinite(pos.longitude) && std::isfinite(pos.altitude);
}

auto isUsable(const ImuSample& sample) -> bool {
  return (sample.delta_time.count() > 0.) && std::isfinite(sample.delta_time.count()) &&
         isFinite(sample.delta_angle.coordinates()) &&
         isFinite(sample.delta_velocity.coordinates());
}

auto isUsable(const GnssSample& sample) -> bool {
  return isFinite(sample.position) && isFinite(sample.velocity.coordinates()) &&
         std::isfinite(sample.horizontal_accuracy) && std::isfinite(sample.vertical_accuracy) &&
         std::isfinite(sample.speed_accuracy);
}

auto isUsable(const GnssHeadingSample& sample) -> bool {
  return std::isfinite(sample.heading) && std::isfinite(sample.accuracy);
}

auto isUsable(const BaroSample& sample) -> bool {
  return std::isfinite(sample.altitude);
}

auto isUsable(const MagSample& sample) -> bool {
  return isFinite(sample.field.coordinates());
}

//-------------------------------------------------------------------------------------------------
/// P ← T P Tᵀ, where T is the identity except for `mat` in the diagonal 3x3 block of each given
/// block: the covariance after those blocks' errors are mapped through `mat`. O(n), not O(n³).
void transformBlocks(Covariance& cov, const Mat3& mat, std::initializer_list<StateBlock> blocks) {
  for (const auto block : blocks) {  // T P: rows of the block
    for (auto col = 0UZ; col < state::SIZE; ++col) {
      const auto rows = mat * Vec3{ cov(block.index, col), cov(block.index + 1UZ, col),
                                    cov(block.index + 2UZ, col) };
      for (auto i = 0UZ; i < 3UZ; ++i) {
        cov(block.index + i, col) = rows(i);
      }
    }
  }
  for (const auto block : blocks) {  // (T P) Tᵀ: columns of the block
    for (auto row = 0UZ; row < state::SIZE; ++row) {
      const auto cols = mat * Vec3{ cov(row, block.index), cov(row, block.index + 1UZ),
                                    cov(row, block.index + 2UZ) };
      for (auto i = 0UZ; i < 3UZ; ++i) {
        cov(row, block.index + i) = cols(i);
      }
    }
  }
}

/// Gate that accepts everything, for pseudo-measurements
constexpr auto NO_GATE = std::numeric_limits<double>::infinity();

/// Heading uncertainty after initialising from the magnetometer (rad)
constexpr auto MAG_HEADING_STD = 0.2;

/// Heading-only magnetometer fusion corrects heading, the gyro bias it drifts with, and the field
/// and offset. Not tilt, nor the states correlated with it (velocity, position, accelerometer
/// bias): through them a field disturbance would reach tilt anyway. Body z is the gyro axis that
/// heading drifts with near level. Banked by φ, sin φ of its correction goes into tilt instead;
/// removing that needs a projection of the gain onto the body-resolved down axis, not a mask.
constexpr auto MAG_HEADING_ONLY_MASK =
    maskOf(state::MAG_FIELD, state::MAG_BIAS).set(state::HEADING).set(state::GYRO_BIAS.index + 2UZ);

/// Magnetometer fusion that only learns the field, when another source owns heading
constexpr auto MAG_FIELD_ONLY_MASK = maskOf(state::MAG_FIELD, state::MAG_BIAS);

}  // namespace

//-------------------------------------------------------------------------------------------------
auto Estimator::create(const Config& config) -> std::expected<Estimator, Error> {
  return validate(config).and_then([](const Config& valid) -> std::expected<Estimator, Error> {
    // Every buffer holds the samples within max_delay of the newest, plus one either side. The
    // down-sampler emits IMU samples at up to twice the filter rate (imu_down_sampler.cpp), and
    // aiding samples are kept at up to twice the filter rate (push()).
    static constexpr auto MAX_RATE_RATIO = 2.;
    const auto max_samples =
        MAX_RATE_RATIO * (std::ceil(valid.max_delay / valid.imu.filter_period) + 1.);
    if (max_samples > static_cast<double>(std::min(IMU_CAPACITY, AID_CAPACITY))) {
      return std::unexpected(Error{ "max_delay / imu.filter_period exceeds buffer capacity" });
    }
    return Estimator{ valid };
  });
}

//-------------------------------------------------------------------------------------------------
Estimator::Estimator(const Config& config)
  : config_(config)
  , max_delay_(std::chrono::duration_cast<Timestamp::duration>(config.max_delay))
  , min_aid_interval_(std::chrono::duration_cast<Timestamp::duration>(config.imu.filter_period) / 2)
  , down_sampler_(config.imu.filter_period)
  , baro_height_{ .offset = HeightBiasEstimator{ config.baro.offset_drift },
                  .reference = config.height_reference == HeightReference::Baro,
    }
  , gnss_height_{ .offset = HeightBiasEstimator{ config.baro.offset_drift },
                  .reference = config.height_reference == HeightReference::Gnss,
    } {
}

//-------------------------------------------------------------------------------------------------
auto Estimator::push(const ImuSample& sample) -> bool {
  // Raw samples must advance in time before they are accumulated: a repeated one would add its
  // motion twice to a filter period, which would not otherwise notice
  if (!isUsable(sample) || (last_imu_time_ && (sample.time <= *last_imu_time_))) {
    return false;
  }
  last_imu_time_ = sample.time;
  const auto filter_sample = down_sampler_.push(sample, state_.gyro_bias);
  if (!filter_sample) {
    extendOutput();  // the period is not complete, but the output follows every raw sample
    return false;
  }
  if (!imu_buffer_.push(*filter_sample)) {
    return false;
  }
  // The fusion horizon trails the newest sample by at least max_delay, so that a sample delayed
  // by up to max_delay is still ahead of it when it arrives. Measured in time, not samples:
  // filter periods vary with the raw IMU rate. The newest sample ends the loop.
  const auto horizon = filter_sample->time - max_delay_;
  auto stepped = false;
  while (imu_buffer_.at(0UZ).time <= horizon) {
    if (const auto oldest = imu_buffer_.popOldest()) {
      step(*oldest);
      stepped = true;
    }
  }
  updateOutput();
  return stepped;
}

//-------------------------------------------------------------------------------------------------
void Estimator::push(const GnssSample& sample) {
  if (config_.gnss.enabled && isUsable(sample)) {
    static_cast<void>(gnss_buffer_.push(delayed(sample, config_.gnss.delay), min_aid_interval_));
  }
}

//-------------------------------------------------------------------------------------------------
void Estimator::push(const GnssHeadingSample& sample) {
  if (config_.gnss_heading.enabled && isUsable(sample)) {
    static_cast<void>(
        heading_buffer_.push(delayed(sample, config_.gnss_heading.delay), min_aid_interval_));
  }
}

//-------------------------------------------------------------------------------------------------
void Estimator::push(const BaroSample& sample) {
  if (config_.baro.enabled && isUsable(sample)) {
    static_cast<void>(baro_buffer_.push(delayed(sample, config_.baro.delay), min_aid_interval_));
  }
}

//-------------------------------------------------------------------------------------------------
void Estimator::push(const MagSample& sample) {
  if ((config_.mag.fusion != MagFusion::Disabled) && isUsable(sample)) {
    static_cast<void>(mag_buffer_.push(delayed(sample, config_.mag.delay), min_aid_interval_));
  }
}

//-------------------------------------------------------------------------------------------------
auto Estimator::estimate() const -> std::optional<Estimate> {
  if (status_.phase == Phase::Aligning) {
    return std::nullopt;
  }
  const auto std_dev = [this](StateBlock block) {
    return linalg::Vector3<Ned>{ std::sqrt(covariance_(block.index, block.index)),
                                 std::sqrt(covariance_(block.index + 1UZ, block.index + 1UZ)),
                                 std::sqrt(covariance_(block.index + 2UZ, block.index + 2UZ)) };
  };
  return Estimate{
    .time = output_time_,
    .attitude = linalg::Rotation<Ned, Body>::fromQuaternion(output_.attitude),
    .velocity = linalg::Vector3<Ned>{ output_.velocity },
    .position = output_.position,
    .gyro_bias = linalg::Vector3<Body>{ output_.gyro_bias },
    .accel_bias = linalg::Vector3<Body>{ output_.accel_bias },
    .attitude_std = std_dev(state::ATTITUDE),
    .velocity_std = std_dev(state::VELOCITY),
    .position_std = std_dev(state::POSITION),
  };
}

//-------------------------------------------------------------------------------------------------
void Estimator::step(const ImuDownSampler::Sample& imu) {
  status_.fusion_time = imu.time;
  if (status_.phase == Phase::Aligning) {
    align(imu);
    return;
  }

  // Prediction: covariance first, because F is evaluated at the state at the start of the interval
  covariance_ =
      predictCovariance(covariance_, state_, imu, config_.process_noise, imu.gyro_bias_jacobians);
  state_ = predictState(state_, imu);
  angular_rate_ = (imu.delta_angle.coordinates() / imu.delta_time.count()) - state_.gyro_bias;
  // Offsets of non-reference height sources drift; the reference's is fixed by definition
  for (auto* source : { &baro_height_, &gnss_height_ }) {
    if (!source->reference) {
      source->offset.predict(imu.delta_time);
    }
  }

  // Fusion of every aiding sample that has reached the horizon, in a fixed order
  controlGnss();
  controlGnssHeading();
  controlBaro();
  controlMag();
  controlPositionHold();
  updateStatus();
}

//-------------------------------------------------------------------------------------------------
void Estimator::align(const ImuSample& imu) {
  // Aiding samples are not used while aligning, except the latest magnetometer reading
  if (const auto mag = mag_buffer_.popUpTo(imu.time)) {
    last_mag_ = mag;
  }
  static_cast<void>(gnss_buffer_.popUpTo(imu.time));
  static_cast<void>(heading_buffer_.popUpTo(imu.time));
  static_cast<void>(baro_buffer_.popUpTo(imu.time));

  const auto dt = imu.delta_time.count();
  const auto angular_rate = linalg::norm(imu.delta_angle.coordinates()) / dt;
  const auto specific_force = linalg::norm(imu.delta_velocity.coordinates()) / dt;
  const auto gravity = normalGravity(0., 0.);
  const auto& align = config_.alignment;
  if ((angular_rate > align.max_angular_rate) ||
      (std::fabs(specific_force - gravity) > align.max_specific_force_error)) {
    alignment_ = {};  // moving: start again
    return;
  }
  alignment_.delta_velocity = alignment_.delta_velocity + imu.delta_velocity.coordinates();
  alignment_.elapsed += imu.delta_time;
  if (alignment_.elapsed >= align.duration) {
    initialise(alignment_.delta_velocity / alignment_.elapsed.count());
  }
}

//-------------------------------------------------------------------------------------------------
void Estimator::initialise(const Vec3& mean_specific_force) {
  // Level: at rest the accelerometer measures f_b = C_nbᵀ [0, 0, -g]
  const auto& force = mean_specific_force;
  auto euler = EulerAngles{
    .roll = std::atan2(-force(1), -force(2)),
    .pitch = std::atan2(force(0), std::hypot(force(1), force(2))),
    .yaw = 0.,
  };
  // Heading: from the magnetometer if available. Dual-antenna GNSS heading, if used, replaces it
  // when its first sample arrives.
  // The magnetometer's heading error grows as the horizontal field shrinks: near a magnetic pole,
  // or from a sensor reading zero, it is no better than no heading at all.
  initial_heading_std_ = config_.alignment.unknown_heading_std;
  if ((config_.mag.fusion != MagFusion::Disabled) && last_mag_) {
    const auto level = fromEulerAngles(euler);
    const auto field_level = level * last_mag_->field.coordinates();
    const auto horizontal = std::hypot(field_level(0), field_level(1));
    const auto heading_std = std::max(MAG_HEADING_STD, config_.mag.noise / horizontal);
    if (heading_std < initial_heading_std_) {
      euler.yaw =
          wrapPi(config_.mag.declination.value_or(0.) - std::atan2(field_level(1), field_level(0)));
      initial_heading_std_ = heading_std;
    }
  }

  state_ = NominalState{};
  state_.attitude = Quat::fromMatrix(fromEulerAngles(euler));
  if ((config_.mag.fusion != MagFusion::Disabled) && last_mag_) {
    state_.mag_field = rotation(state_) * last_mag_->field.coordinates();
    mag_initialised_ = true;
    status_.mag.last_fused = status_.fusion_time;
  }
  covariance_ = initialCovariance();
  held_position_ = state_.position;
  status_.phase = Phase::Running;
}

//-------------------------------------------------------------------------------------------------
auto Estimator::initialCovariance() const -> Covariance {
  using namespace state;
  const auto& align = config_.alignment;
  auto cov = Covariance{};
  const auto set = [&cov](StateBlock block, double std_dev) {
    for (auto i = block.index; i < block.index + block.size; ++i) {
      cov(i, i) = square(std_dev);
    }
  };
  set(ATTITUDE, align.tilt_std);
  cov(HEADING, HEADING) = square(initial_heading_std_);
  set(VELOCITY, align.velocity_std);
  set(POSITION, status_.position_known ? config_.gnss.min_position_std : align.position_std);
  set(GYRO_BIAS, align.gyro_bias_std);
  set(ACCEL_BIAS, align.accel_bias_std);
  set(MAG_FIELD, align.mag_field_std);
  set(MAG_BIAS, align.mag_bias_std);
  return cov;
}

//-------------------------------------------------------------------------------------------------
void Estimator::updateOutput() {
  if (status_.phase == Phase::Aligning) {
    return;
  }
  // Propagate the delayed solution through the buffered IMU samples to the present. Exact, and
  // cheap at these state sizes; PX4 instead runs a complementary filter (docs/design.md).
  buffered_output_ = state_;
  output_time_ = status_.fusion_time;
  for (auto i = 0UZ; i < imu_buffer_.size(); ++i) {
    buffered_output_ = predictState(buffered_output_, imu_buffer_.at(i));
    output_time_ = imu_buffer_.at(i).time;
  }
  output_ = buffered_output_;
}

//-------------------------------------------------------------------------------------------------
void Estimator::extendOutput() {
  if (status_.phase == Phase::Aligning) {
    return;
  }
  // From the end of the buffer, through the raw samples of the period in progress: one step
  if (const auto partial = down_sampler_.pending()) {
    output_ = predictState(buffered_output_, *partial);
    output_time_ = partial->time;
  }
}

//-------------------------------------------------------------------------------------------------
void Estimator::controlGnss() {
  const auto sample = gnss_buffer_.popUpTo(status_.fusion_time);
  if (!sample) {
    return;
  }
  const auto& cfg = config_.gnss;
  // Written so that NaN accuracies fail
  const auto usable = (sample->fix >= cfg.min_fix) &&
                      (sample->horizontal_accuracy <= cfg.max_horizontal_accuracy) &&
                      (sample->vertical_accuracy <= cfg.max_vertical_accuracy) &&
                      (sample->speed_accuracy <= cfg.max_speed_accuracy);
  if (!usable) {
    return;
  }
  const auto& antenna = cfg.antenna.coordinates();
  const auto velocity_var = square(std::max(sample->speed_accuracy, cfg.min_velocity_std));
  const auto position_var = square(std::max(sample->horizontal_accuracy, cfg.min_position_std));
  const auto height_var = square(std::max(sample->vertical_accuracy, cfg.min_position_std));

  if (!status_.position_known) {
    // First fix: set position, velocity and altitude to it. This fixes the altitude datum to the
    // ellipsoid: a barometer reference keeps its offset from here on. GNSS height is absolute, so
    // its offset from this altitude is zero; exactly so when it is the reference.
    resetHorizontalPosition(*sample, position_var);
    resetVelocity(*sample, velocity_var);
    resetAltitude(altitude(state_, sample->position.altitude, antenna, height_var), gnss_height_);
    gnss_height_.offset.reset(0., gnss_height_.reference ? 0. : height_var);
    gnss_height_.initialised = true;
    status_.gnss_height.last_fused = status_.fusion_time;
    status_.position_known = true;
    return;
  }

  const auto velocity_obs =
      gnssVelocity(state_, sample->velocity.coordinates(), antenna, angular_rate_, velocity_var);
  if (!fuseAndApply(velocity_obs, cfg.velocity_gate, ALL_STATES, status_.gnss_velocity) &&
      !recentlyFused(status_.gnss_velocity)) {
    // Rejected for longer than the timeout: trust GNSS again. The reset takes position from this
    // sample too: fusing it as well would count the one measurement twice.
    resetHorizontalPosition(*sample, position_var);
    resetVelocity(*sample, velocity_var);
    ++status_.gnss_velocity.resets;
  } else {
    const auto position_obs =
        gnssHorizontalPosition(state_, sample->position, antenna, position_var);
    if (!fuseAndApply(position_obs, cfg.position_gate, ALL_STATES, status_.gnss_position) &&
        !recentlyFused(status_.gnss_position)) {
      // Velocity was just fused, or rejected but recently fused: it keeps its estimate and the
      // correlations that fusion made. Resetting it from this sample would use it twice.
      resetHorizontalPosition(*sample, position_var);
      ++status_.gnss_position.resets;
    }
  }

  fuseHeight(gnss_height_, status_.gnss_height, sample->position.altitude, antenna, height_var,
             cfg.height_gate);
}

//-------------------------------------------------------------------------------------------------
void Estimator::controlGnssHeading() {
  const auto sample = heading_buffer_.popUpTo(status_.fusion_time);
  if (!sample) {
    return;
  }
  const auto& cfg = config_.gnss_heading;
  const auto variance = square(std::max(sample->accuracy, cfg.min_std));
  const auto observe = [&] {
    return gnssHeading(state_, sample->heading, cfg.baseline.coordinates(), variance);
  };
  const auto obs = observe();
  if (!obs) {
    return;  // The baseline is tilted near vertical: its azimuth says nothing about heading
  }
  auto& aid = status_.gnss_heading;
  if (!status_.heading_from_gnss || !recentlyFused(aid)) {
    // First sample, or rejected for too long: align heading to it. The heading error is then that
    // of the measurement, plus what tilt errors do to the azimuth of a baseline that is not level.
    turnHeading(obs->innovation);
    if (const auto turned = observe()) {
      resetToObservation(covariance_, state::HEADING, *turned);
    }
    status_.heading_from_gnss = true;
    aid.last_fused = status_.fusion_time;
    ++aid.resets;
    return;
  }
  static_cast<void>(fuseAndApply(std::array{ *obs }, cfg.gate, ALL_STATES, aid));
}

//-------------------------------------------------------------------------------------------------
void Estimator::controlBaro() {
  if (const auto sample = baro_buffer_.popUpTo(status_.fusion_time)) {
    fuseHeight(baro_height_, status_.baro, sample->altitude, Vec3{}, square(config_.baro.noise),
               config_.baro.gate);
  }
}

//-------------------------------------------------------------------------------------------------
// NOLINTBEGIN(bugprone-easily-swappable-parameters)
void Estimator::fuseHeight(HeightSource& source, AidStatus& aid, double measured,
                           const Vec3& point_b, double variance, double gate) {
  // NOLINTEND(bugprone-easily-swappable-parameters)
  static constexpr auto DOWN = state::POSITION.index + 2UZ;
  const auto altitude_var = covariance_(DOWN, DOWN);
  // The raw innovation is the reading's offset from the predicted reading: z - h
  const auto raw = altitude(state_, measured, point_b, variance);

  if (!source.initialised) {
    if (!altitude_known_) {
      // The first height reading of any source sets the altitude, so the vertical channel is
      // aided from the start. Relative to it, this source's offset is zero by construction.
      resetAltitude(raw, source);
      source.offset.reset(0., 0.);
    } else {
      // The reference keeps the offset it starts with; the others learn theirs
      source.offset.reset(raw.innovation, source.reference ? 0. : variance + altitude_var);
    }
    source.initialised = true;
    aid.last_fused = status_.fusion_time;
    return;
  }

  if (!source.reference) {
    source.offset.update(raw.innovation, variance + altitude_var);
  }
  auto obs = raw;
  obs.innovation = raw.innovation - source.offset.bias();
  obs.variance = variance + source.offset.variance();
  if (!fuseAndApply(std::array{ obs }, gate, ALL_STATES, aid) && !recentlyFused(aid)) {
    // Rejected for too long. The reference resets altitude to itself, keeping its offset; others
    // re-learn the offset.
    if (source.reference) {
      resetAltitude(obs, source);
    } else {
      source.offset.reset(raw.innovation, variance + altitude_var);
    }
    aid.last_fused = status_.fusion_time;
    ++aid.resets;
  }
}

//-------------------------------------------------------------------------------------------------
void Estimator::controlMag() {
  if (config_.mag.fusion == MagFusion::Disabled) {
    return;
  }
  const auto sample = mag_buffer_.popUpTo(status_.fusion_time);
  if (!sample) {
    return;
  }
  const auto& cfg = config_.mag;
  const auto& measured = sample->field.coordinates();
  auto& aid = status_.mag;
  if (!mag_initialised_ || !recentlyFused(aid)) {
    // Learn the Earth field afresh: the field seen now, rotated to NED by the current attitude
    state_.mag_field = rotation(state_) * (measured - state_.mag_bias);
    resetBlock(state::MAG_FIELD, square(config_.alignment.mag_field_std));
    mag_initialised_ = true;
    aid.last_fused = status_.fusion_time;
    ++aid.resets;
    return;
  }

  static_cast<void>(
      fuseAndApply(magneticField(state_, measured, square(cfg.noise)), cfg.gate, magMask(), aid));

  // Without another heading reference, pin the field's declination so that field and heading
  // cannot rotate together unobserved
  if (!status_.gnss_heading.fusing && cfg.declination) {
    if (const auto obs =
            magneticDeclination(state_, *cfg.declination, square(cfg.declination_std))) {
      auto pseudo = AidStatus{};
      static_cast<void>(
          fuseAndApply(std::array{ *obs }, NO_GATE, maskOf(state::MAG_FIELD), pseudo));
    }
  }
}

//-------------------------------------------------------------------------------------------------
auto Estimator::magMask() const -> StateMask {
  // When dual-antenna GNSS owns heading, the magnetometer only learns the field (partial update)
  if (status_.gnss_heading.fusing) {
    return MAG_FIELD_ONLY_MASK;
  }
  switch (config_.mag.fusion) {
    case MagFusion::HeadingOnly:
      return MAG_HEADING_ONLY_MASK;
    case MagFusion::Full:
    case MagFusion::Disabled:
      return ALL_STATES;
  }
  return ALL_STATES;
}

//-------------------------------------------------------------------------------------------------
void Estimator::controlPositionHold() {
  // Before the first GNSS fix, hold position so that its variance, and the velocity variance that
  // correlates with it, stay bounded
  if (!status_.position_known) {
    auto pseudo = AidStatus{};
    static_cast<void>(
        fuseAndApply(positionHold(state_, held_position_, square(config_.position_hold_std)),
                     NO_GATE, ALL_STATES, pseudo));
  }
}

//-------------------------------------------------------------------------------------------------
auto Estimator::fuseAndApply(std::span<const ScalarObservation> observations, double gate,
                             const StateMask& mask, AidStatus& aid) -> bool {
  const auto result = fuse(covariance_, observations, gate, mask);
  aid.test_ratio = result.max_test_ratio;
  switch (result.status) {
    case FusionStatus::Fused:
      applyCorrection(result.correction);
      aid.last_fused = status_.fusion_time;
      ++aid.fused;
      return true;
    case FusionStatus::Rejected:
      ++aid.rejected;
      return false;
    case FusionStatus::NumericalFailure:
      // P is no longer a valid covariance: start it again from the initial uncertainties
      ++status_.numerical_failures;
      covariance_ = initialCovariance();
      return false;
  }
  return false;
}

//-------------------------------------------------------------------------------------------------
void Estimator::applyCorrection(const StateVector& correction) {
  state_ = inject(state_, correction);
  // δθ was the error of the attitude before the correction. Relative to the corrected attitude it
  // is δθ' = Log(Exp(δθ) Exp(-δθ̂)) ≈ (I + ½[δθ̂]x)(δθ - δθ̂): carry P over with that Jacobian
  // (Solà 2017, sections 6.3 and 7)
  static constexpr auto HALF = 0.5;
  transformBlocks(covariance_,
                  linalg::identity<3>() + (skew(block<state::ATTITUDE>(correction)) * HALF),
                  { state::ATTITUDE });
  // Bias estimates are clamped to physically plausible ranges
  const auto clamp = [](Vec3& vec, double limit) {
    for (auto i = 0UZ; i < 3UZ; ++i) {
      vec(i) = std::clamp(vec(i), -limit, limit);
    }
  };
  clamp(state_.gyro_bias, config_.imu.gyro_bias_limit);
  clamp(state_.accel_bias, config_.imu.accel_bias_limit);
}

//-------------------------------------------------------------------------------------------------
void Estimator::resetBlock(StateBlock block, double variance) {
  // A reset makes the reset states independent of everything else: their old correlations
  // described errors that no longer exist
  for (auto i = block.index; i < block.index + block.size; ++i) {
    for (auto j = 0UZ; j < state::SIZE; ++j) {
      covariance_(i, j) = 0.;
      covariance_(j, i) = 0.;
    }
    covariance_(i, i) = variance;
  }
}

//-------------------------------------------------------------------------------------------------
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
// The IMU's position and velocity follow from the antenna's through a lever arm that attitude (and,
// for velocity, gyro bias) rotates: the resets below inherit that uncertainty, and its correlations
void Estimator::resetHorizontalPosition(const GnssSample& sample, double variance) {
  const auto& antenna = config_.gnss.antenna.coordinates();
  // The IMU is at the antenna minus the lever arm
  const auto imu_position = displace(sample.position, -(rotation(state_) * antenna));
  state_.position.latitude = imu_position.latitude;
  state_.position.longitude = imu_position.longitude;
  const auto obs = gnssHorizontalPosition(state_, sample.position, antenna, variance);
  for (auto axis = 0UZ; axis < obs.size(); ++axis) {
    resetToObservation(covariance_, state::POSITION.index + axis, obs.at(axis));
  }
  status_.gnss_position.last_fused = status_.fusion_time;
}

//-------------------------------------------------------------------------------------------------
void Estimator::resetVelocity(const GnssSample& sample, double variance) {
  const auto& antenna = config_.gnss.antenna.coordinates();
  state_.velocity =
      sample.velocity.coordinates() - (rotation(state_) * linalg::cross(angular_rate_, antenna));
  const auto obs =
      gnssVelocity(state_, sample.velocity.coordinates(), antenna, angular_rate_, variance);
  for (auto axis = 0UZ; axis < obs.size(); ++axis) {
    resetToObservation(covariance_, state::VELOCITY.index + axis, obs.at(axis));
  }
  status_.gnss_velocity.last_fused = status_.fusion_time;
}

//-------------------------------------------------------------------------------------------------
void Estimator::turnHeading(double angle) {
  // Rotate the attitude about down. The Earth field state turns with it, so the magnetometer stays
  // consistent with the new heading. Their errors, both resolved in NED, turn too.
  const auto rotation_ned = Vec3{ 0., 0., angle };
  const auto turn = expMatrix(rotation_ned);
  state_.attitude = linalg::normalized(expQuaternion(rotation_ned) * state_.attitude);
  state_.mag_field = turn * state_.mag_field;
  transformBlocks(covariance_, turn, { state::ATTITUDE, state::MAG_FIELD });
}

//-------------------------------------------------------------------------------------------------
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void Estimator::resetAltitude(const ScalarObservation& obs, const HeightSource& to) {
  // Moving the altitude by the innovation makes the observation agree. Its uncertainty is the
  // reading's, plus what attitude does to a lever arm: an antenna ahead of the IMU rises with
  // pitch. That and its correlations carry over. The lever arm is unchanged by the move, so the
  // observation's Jacobian still holds.
  static constexpr auto DOWN = state::POSITION.index + 2UZ;
  state_.position.altitude += obs.innovation;
  resetToObservation(covariance_, DOWN, obs);
  altitude_known_ = true;

  // Offsets are relative to the altitude (b = z - h): shift them with it, except that of the
  // source the altitude is reset to, which the new altitude matches. The reference's offset stays
  // exact by definition. The others inherit the uncertainty of the new altitude.
  for (auto* source : { &baro_height_, &gnss_height_ }) {
    if (source->initialised && (source != &to)) {
      const auto added = source->reference ? 0. : covariance_(DOWN, DOWN);
      source->offset.reset(source->offset.bias() - obs.innovation,
                           source->offset.variance() + added);
    }
  }
}

//-------------------------------------------------------------------------------------------------
auto Estimator::recentlyFused(const AidStatus& aid) const -> bool {
  return aid.last_fused && ((status_.fusion_time - *aid.last_fused) <= config_.reset_timeout);
}

//-------------------------------------------------------------------------------------------------
void Estimator::updateStatus() {
  for (auto* aid : {
           &status_.gnss_position,
           &status_.gnss_velocity,
           &status_.gnss_height,
           &status_.gnss_heading,
           &status_.baro,
           &status_.mag,
       }) {
    aid->fusing = recentlyFused(*aid);
  }
}

}  // namespace grape::ekf
