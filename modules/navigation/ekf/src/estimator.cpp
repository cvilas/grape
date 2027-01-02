//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/ekf/estimator.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <concepts>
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
/// Every value of a sample must be finite: one NaN would spread through the whole state
template <std::same_as<double>... Values>
auto isFinite(Values... values) -> bool {
  return (std::isfinite(values) && ...);
}

template <typename Frame>
auto isFinite(const linalg::Vector3<Frame>& vec) -> bool {
  return linalg::detail::isFinite(vec.coordinates());
}

auto isUsable(const ImuSample& sample) -> bool {
  return (sample.delta_time.count() > 0.) && isFinite(sample.delta_time.count()) &&
         isFinite(sample.delta_angle) && isFinite(sample.delta_velocity);
}

auto isUsable(const GnssSample& sample) -> bool {
  const auto& pos = sample.position;
  return isFinite(pos.latitude, pos.longitude, pos.altitude, sample.horizontal_accuracy,
                  sample.vertical_accuracy, sample.speed_accuracy) &&
         isFinite(sample.velocity);
}

auto isUsable(const GnssHeadingSample& sample) -> bool {
  return isFinite(sample.heading, sample.accuracy);
}

auto isUsable(const BaroSample& sample) -> bool {
  return isFinite(sample.altitude);
}

auto isUsable(const MagSample& sample) -> bool {
  return isFinite(sample.field);
}

//-------------------------------------------------------------------------------------------------
/// P ← T P Tᵀ, where T is the identity except for `mat` in the diagonal 3x3 block of each given
/// block: the covariance after those blocks' errors are mapped through `mat`
template <StateBlock... Blocks>
void transformBlocks(Covariance& cov, const Mat3& mat) {
  using linalg::submatrix;
  static constexpr auto SIZE = state::SIZE;
  const auto mat_t = linalg::transpose(mat);
  (linalg::setSubmatrix<Blocks.index, 0UZ>(cov, mat * submatrix<Blocks.index, 0UZ, 3UZ, SIZE>(cov)),
   ...);
  (linalg::setSubmatrix<0UZ, Blocks.index>(cov,
                                           submatrix<0UZ, Blocks.index, SIZE, 3UZ>(cov) * mat_t),
   ...);
}

/// Gate that accepts everything, for pseudo-measurements
constexpr auto NO_GATE = std::numeric_limits<double>::infinity();

/// Heading uncertainty after initialising from the magnetometer (rad)
constexpr auto MAG_HEADING_STD = 0.2;

/// Heading-only magnetometer fusion corrects heading, and the gyro bias it drifts with. Not tilt,
/// nor the states correlated with it (velocity, position, accelerometer bias): through them a field
/// disturbance would reach tilt anyway. Nor the offset, which a heading error can pass for. All
/// three gyro axes, as any of them may be the vertical one.
constexpr auto MAG_HEADING_ONLY_MASK = maskOf(state::GYRO_BIAS).set(state::HEADING);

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
auto Estimator::makeHeightSource(const Config& config, HeightReference source) -> HeightSource {
  const auto reference = config.height_reference == source;
  return {
    .offset = HeightBiasEstimator{ reference ? 0. : config.baro.offset_drift },
    .reference = reference,
  };
}

//-------------------------------------------------------------------------------------------------
Estimator::Estimator(const Config& config)
  : config_(config)
  , max_delay_(std::chrono::duration_cast<Timestamp::duration>(config.max_delay))
  , min_aid_interval_(std::chrono::duration_cast<Timestamp::duration>(config.imu.filter_period) / 2)
  , down_sampler_(config.imu.filter_period)
  , baro_height_{ makeHeightSource(config, HeightReference::Baro) }
  , gnss_height_{ makeHeightSource(config, HeightReference::Gnss) } {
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
  imu_buffer_.push(*filter_sample);
  // The fusion horizon trails the newest sample by at least max_delay, so that a sample delayed
  // by up to max_delay is still ahead of it when it arrives. Measured in time, not samples:
  // filter periods vary with the raw IMU rate.
  auto stepped = false;
  while (const auto imu = imu_buffer_.popOldest(filter_sample->time - max_delay_)) {
    step(*imu);
    stepped = true;
  }
  updateOutput();
  return stepped;
}

//-------------------------------------------------------------------------------------------------
template <typename Sample>
void Estimator::buffer(AidBuffer<Sample>& buffer, Sample sample, bool enabled, Seconds delay) {
  if (enabled && isUsable(sample)) {
    sample.time -= std::chrono::duration_cast<Timestamp::duration>(delay);
    buffer.push(sample, min_aid_interval_);
  }
}

//-------------------------------------------------------------------------------------------------
void Estimator::push(const GnssSample& sample) {
  buffer(gnss_buffer_, sample, config_.gnss.enabled, config_.gnss.delay);
}

//-------------------------------------------------------------------------------------------------
void Estimator::push(const GnssHeadingSample& sample) {
  buffer(heading_buffer_, sample, config_.gnss_heading.enabled, config_.gnss_heading.delay);
}

//-------------------------------------------------------------------------------------------------
void Estimator::push(const BaroSample& sample) {
  buffer(baro_buffer_, sample, config_.baro.enabled, config_.baro.delay);
}

//-------------------------------------------------------------------------------------------------
void Estimator::push(const MagSample& sample) {
  buffer(mag_buffer_, sample, config_.mag.fusion != MagFusion::Disabled, config_.mag.delay);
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
    .utc_time = {},  // for the publisher to set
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
  baro_height_.offset.predict(imu.delta_time);
  gnss_height_.offset.predict(imu.delta_time);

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
  gnss_buffer_.popUpTo(imu.time);
  heading_buffer_.popUpTo(imu.time);
  baro_buffer_.popUpTo(imu.time);

  const auto dt = imu.delta_time.count();
  const auto angular_rate = linalg::norm(imu.delta_angle.coordinates()) / dt;
  const auto specific_force = linalg::norm(imu.delta_velocity.coordinates()) / dt;
  const auto& align = config_.alignment;
  if ((angular_rate > align.max_angular_rate) ||
      (std::fabs(specific_force - wgs84::EQUATORIAL_GRAVITY) > align.max_specific_force_error)) {
    alignment_ = {};  // moving: start again
    return;
  }
  alignment_.delta_angle = alignment_.delta_angle + imu.delta_angle.coordinates();
  alignment_.delta_velocity = alignment_.delta_velocity + imu.delta_velocity.coordinates();
  alignment_.elapsed += imu.delta_time;
  if (alignment_.elapsed >= align.duration) {
    initialise(alignment_);
  }
}

//-------------------------------------------------------------------------------------------------
void Estimator::initialise(const Alignment& still) {
  // Level: at rest the accelerometer measures f_b = C_nbᵀ [0, 0, -g]
  const auto& force = still.delta_velocity;
  const auto euler = EulerAngles{
    .roll = std::atan2(-force(1), -force(2)),
    .pitch = std::atan2(force(0), std::hypot(force(1), force(2))),
    .yaw = 0.,
  };
  state_ = NominalState{};
  state_.attitude = Quat::fromMatrix(fromEulerAngles(euler));
  // At rest the gyro measures its bias. Earth's rotation, 0.004 deg/s, is left in it.
  state_.gyro_bias = still.delta_angle / still.elapsed.count();
  // Heading: from the magnetometer if available. Dual-antenna GNSS heading, if used, replaces it
  // when its first sample arrives.
  initial_heading_std_ = config_.alignment.unknown_heading_std;
  if (last_mag_) {
    const auto measured = last_mag_->field.coordinates();
    initial_heading_std_ = turnToMagHeading(measured).value_or(initial_heading_std_);
    state_.mag_field = rotation(state_) * measured;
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
    setVariance(cov, block, square(std_dev));
  };
  set(ATTITUDE, align.tilt_std);
  cov(HEADING, HEADING) = square(initial_heading_std_);
  set(VELOCITY, align.velocity_std);
  set(POSITION,
      status_.gnss_position.last_fused ? config_.gnss.min_position_std : align.position_std);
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

  if (!status_.gnss_position.last_fused) {
    // First fix: set position, velocity and altitude to it. This fixes the altitude datum to the
    // ellipsoid: a barometer reference keeps its offset from here on. GNSS height is absolute, so
    // its offset from this altitude is zero; exactly so when it is the reference.
    resetHorizontalPosition(*sample, position_var);
    resetVelocity(*sample, velocity_var);
    resetAltitude(altitude(state_, sample->position.altitude, antenna, height_var), gnss_height_);
    gnss_height_.offset.reset(0., gnss_height_.reference ? 0. : height_var);
    gnss_height_.initialised = true;
    status_.gnss_height.last_fused = status_.fusion_time;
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
    const auto position_obs = horizontalPosition(state_, sample->position, antenna, position_var);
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
  if (!recentlyFused(aid)) {
    // First sample, or rejected for too long: align heading to it. The heading error is then that
    // of the measurement, plus what tilt errors do to the azimuth of a baseline that is not level.
    turnHeading(obs->innovation);
    if (const auto turned = observe()) {
      resetToObservation(covariance_, state::HEADING, *turned);
    }
    aid.last_fused = status_.fusion_time;
    ++aid.resets;
    return;
  }
  fuseAndApply(std::array{ *obs }, cfg.gate, ALL_STATES, aid);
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
  const auto altitude_var = covariance_(state::DOWN, state::DOWN);
  // The raw innovation is the reading's offset from the predicted reading: z - h
  const auto raw = altitude(state_, measured, point_b, variance);

  if (!source.initialised) {
    if (!baro_height_.initialised && !gnss_height_.initialised) {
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

  auto obs = raw;
  obs.innovation = raw.innovation - source.offset.bias();
  obs.variance = variance + source.offset.variance();
  if (fuseAndApply(std::array{ obs }, gate, ALL_STATES, aid)) {
    // Learn the offset from accepted readings only: a rejected step would otherwise pull it along
    // until the gate let the rest of the step into altitude
    source.offset.update(raw.innovation, variance + altitude_var);
  } else if (!recentlyFused(aid)) {
    // Rejected for too long. The reference resets altitude to itself, keeping its offset; others
    // re-learn the offset.
    if (source.reference) {
      resetAltitude(obs, source);
      if (!status_.gnss_velocity.fusing) {
        resetVerticalVelocity();
      }
    } else {
      source.offset.reset(raw.innovation, variance + altitude_var);
    }
    aid.last_fused = status_.fusion_time;
    ++aid.resets;
  }
}

//-------------------------------------------------------------------------------------------------
void Estimator::controlMag() {
  const auto sample = mag_buffer_.popUpTo(status_.fusion_time);
  if (!sample) {
    return;
  }
  const auto& cfg = config_.mag;
  const auto& measured = sample->field.coordinates();
  auto& aid = status_.mag;
  if (!recentlyFused(aid)) {
    resetMag(measured);
    aid.last_fused = status_.fusion_time;
    ++aid.resets;
    return;
  }

  // When dual-antenna GNSS owns heading, the magnetometer only learns the field
  const auto gnss_owns_heading = status_.gnss_heading.fusing;
  if (!gnss_owns_heading && (cfg.fusion == MagFusion::HeadingOnly)) {
    if (const auto obs =
            magneticHeading(state_, measured, cfg.declination.value_or(0.), cfg.noise)) {
      fuseAndApply(std::array{ *obs }, cfg.gate, MAG_HEADING_ONLY_MASK, aid);
    }
    return;
  }
  const auto& mask = gnss_owns_heading ? MAG_FIELD_ONLY_MASK : ALL_STATES;
  fuseAndApply(magneticField(state_, measured, square(cfg.noise)), cfg.gate, mask, aid);

  // Without another heading reference, pin the field's declination so that field and heading
  // cannot rotate together unobserved
  if (!gnss_owns_heading && cfg.declination) {
    if (const auto obs =
            magneticDeclination(state_, *cfg.declination, square(cfg.declination_std))) {
      auto pseudo = AidStatus{};
      fuseAndApply(std::array{ *obs }, NO_GATE, maskOf(state::MAG_FIELD), pseudo);
    }
  }
}

//-------------------------------------------------------------------------------------------------
void Estimator::controlPositionHold() {
  // Before the first GNSS fix, hold position so that its variance, and the velocity variance that
  // correlates with it, stay bounded
  if (!status_.gnss_position.last_fused) {
    auto pseudo = AidStatus{};
    fuseAndApply(
        horizontalPosition(state_, held_position_, Vec3{}, square(config_.position_hold_std)),
        NO_GATE, ALL_STATES, pseudo);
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
  transformBlocks<state::ATTITUDE>(covariance_, linalg::identity<3>() +
                                                    (skew(block<state::ATTITUDE>(correction)) / 2));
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
// The IMU's position and velocity follow from the antenna's through a lever arm that attitude (and,
// for velocity, gyro bias) rotates: the resets below inherit that uncertainty, and its correlations
void Estimator::resetHorizontalPosition(const GnssSample& sample, double variance) {
  const auto& antenna = config_.gnss.antenna.coordinates();
  // The IMU is at the antenna minus the lever arm
  const auto imu_position = displace(sample.position, -(rotation(state_) * antenna));
  state_.position.latitude = imu_position.latitude;
  state_.position.longitude = imu_position.longitude;
  const auto obs = horizontalPosition(state_, sample.position, antenna, variance);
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
auto Estimator::turnToMagHeading(const Vec3& measured) -> std::optional<double> {
  // The error grows as the horizontal field shrinks: near a magnetic pole, or from a sensor reading
  // zero, this is no better than no heading at all
  const auto& cfg = config_.mag;
  const auto obs = magneticHeading(state_, measured, cfg.declination.value_or(0.), cfg.noise);
  if (!obs) {
    return std::nullopt;
  }
  const auto heading_std = std::max(MAG_HEADING_STD, std::sqrt(obs->variance));
  if (heading_std >= config_.alignment.unknown_heading_std) {
    return std::nullopt;
  }
  turnHeading(obs->innovation);
  return heading_std;
}

//-------------------------------------------------------------------------------------------------
void Estimator::resetMag(const Vec3& measured) {
  // GNSS observes heading directly with two antennas, and through velocity with one. Without it,
  // only the magnetometer does: a long disagreement then means that heading has drifted.
  if (!status_.gnss_heading.fusing && !status_.gnss_velocity.fusing) {
    if (const auto heading_std = turnToMagHeading(measured)) {
      auto obs = ScalarObservation{};
      obs.jacobian(state::HEADING) = 1.;
      obs.variance = square(*heading_std);
      resetToObservation(covariance_, state::HEADING, obs);
    }
  }
  // The field seen now, rotated to NED by the attitude
  state_.mag_field = rotation(state_) * (measured - state_.mag_bias);
  // The error of the new field has nothing to do with that of the old one
  transformBlocks<state::MAG_FIELD>(covariance_, Mat3{});
  setVariance(covariance_, state::MAG_FIELD, square(config_.alignment.mag_field_std));
}

//-------------------------------------------------------------------------------------------------
void Estimator::turnHeading(double angle) {
  // Rotate the attitude about down. The Earth field state turns with it, so the magnetometer stays
  // consistent with the new heading. Their errors, both resolved in NED, turn too.
  const auto rotation_ned = Vec3{ 0., 0., angle };
  const auto turn = expMatrix(rotation_ned);
  state_.attitude = linalg::normalized(expQuaternion(rotation_ned) * state_.attitude);
  state_.mag_field = turn * state_.mag_field;
  transformBlocks<state::ATTITUDE, state::MAG_FIELD>(covariance_, turn);
}

//-------------------------------------------------------------------------------------------------
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void Estimator::resetAltitude(const ScalarObservation& obs, const HeightSource& to) {
  // Moving the altitude by the innovation makes the observation agree. Its uncertainty is the
  // reading's, plus what attitude does to a lever arm: an antenna ahead of the IMU rises with
  // pitch. That and its correlations carry over. The lever arm is unchanged by the move, so the
  // observation's Jacobian still holds.
  using state::DOWN;
  state_.position.altitude += obs.innovation;
  resetToObservation(covariance_, DOWN, obs);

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
void Estimator::resetVerticalVelocity() {
  static constexpr auto VELOCITY_DOWN = state::VELOCITY.index + 2UZ;
  state_.velocity(2) = 0.;
  auto obs = ScalarObservation{};
  obs.jacobian(VELOCITY_DOWN) = 1.;
  obs.variance = square(config_.alignment.velocity_std);
  resetToObservation(covariance_, VELOCITY_DOWN, obs);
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
