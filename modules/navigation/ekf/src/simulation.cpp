//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/ekf/simulation.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "grape/ekf/geodesy.h"

namespace grape::ekf {

namespace {

//-------------------------------------------------------------------------------------------------
auto toDuration(Seconds seconds) -> Timestamp::duration {
  return std::chrono::round<Timestamp::duration>(seconds);
}

//-------------------------------------------------------------------------------------------------
/// Speed profile: smoothstep from 0 to full speed, so acceleration is continuous at both ends
struct SpeedProfile {
  double speed{ 0. };         //!< V (m/s)
  double acceleration{ 0. };  //!< dV/dt (m/s²)
  double distance{ 0. };      //!< ∫V dt (m)
};

//-------------------------------------------------------------------------------------------------
auto speedProfile(const SimulationConfig& config, double tau) -> SpeedProfile {
  const auto ramp = config.ramp_time.count();
  const auto v_max = config.speed;
  if (tau <= 0.) {
    return {};
  }
  if (tau >= ramp) {
    static constexpr auto HALF = 0.5;
    return { .speed = v_max, .acceleration = 0., .distance = v_max * ((HALF * ramp) + tau - ramp) };
  }
  // V = V_max (3s² - 2s³), s = τ / T. Its integral is V_max T (s³ - s⁴/2).
  static constexpr auto TWO = 2.;
  static constexpr auto THREE = 3.;
  static constexpr auto SIX = 6.;
  const auto frac = tau / ramp;
  const auto frac2 = frac * frac;
  return {
    .speed = v_max * frac2 * (THREE - (TWO * frac)),
    .acceleration = v_max * SIX * frac * (1. - frac) / ramp,
    .distance = v_max * ramp * frac2 * frac * (1. - (frac / TWO)),
  };
}

}  // namespace

//-------------------------------------------------------------------------------------------------
Simulator::Simulator(const SimulationConfig& config)
  : config_(config), imu_period_(toDuration(config.imu_period)), rng_(config.seed) {
}

//-------------------------------------------------------------------------------------------------
auto Simulator::truth(Timestamp time) const -> Truth {
  const auto tau = Seconds{ time - startTime() - toDuration(config_.still_time) }.count();
  const auto profile = speedProfile(config_, tau);
  const auto radius = config_.turn_radius;
  const auto gravity = normalGravity(config_.origin.latitude, config_.origin.altitude);

  // Horizontal: arc of a circle, heading along the path
  const auto yaw0 = config_.initial_yaw;
  const auto yaw = yaw0 + (profile.distance / radius);
  const auto yaw_rate = profile.speed / radius;
  const auto north = radius * (std::sin(yaw) - std::sin(yaw0));
  const auto east = -radius * (std::cos(yaw) - std::cos(yaw0));

  // Vertical: h = h0 + A (1 - cos Ω τ)
  const auto omega_h = 2. * std::numbers::pi / config_.climb_period.count();
  const auto amp = config_.climb_amplitude;
  const auto moving = tau > 0.;
  const auto up = moving ? amp * (1. - std::cos(omega_h * tau)) : 0.;
  const auto up_rate = moving ? amp * omega_h * std::sin(omega_h * tau) : 0.;
  const auto up_accel = moving ? amp * omega_h * omega_h * std::cos(omega_h * tau) : 0.;

  const auto heading = Vec3{ std::cos(yaw), std::sin(yaw), 0. };
  const auto normal = Vec3{ -std::sin(yaw), std::cos(yaw), 0. };
  const auto velocity = (heading * profile.speed) + Vec3{ 0., 0., -up_rate };
  const auto accel = (heading * profile.acceleration) + (normal * (profile.speed * yaw_rate)) +
                     Vec3{ 0., 0., -up_accel };

  // Coordinated turn: bank so that lift balances centripetal acceleration
  const auto lateral = profile.speed * profile.speed / (radius * gravity);
  const auto roll = std::atan(lateral);
  const auto roll_rate =
      (2. * profile.speed * profile.acceleration / (radius * gravity)) / (1. + (lateral * lateral));
  const auto c_nb = fromEulerAngles({ .roll = roll, .pitch = 0., .yaw = yaw });
  // Euler rates to body rates, for zero pitch
  const auto body_rate = Vec3{ roll_rate, yaw_rate * std::sin(roll), yaw_rate * std::cos(roll) };

  const auto position = displace(config_.origin, Vec3{ north, east, -up });
  const auto earth_rate = earthRate(position.latitude);
  const auto transport_rate = transportRate(position, velocity);
  const auto g_n = Vec3{ 0., 0., normalGravity(position.latitude, position.altitude) };
  const auto coriolis = linalg::cross(earth_rate + earth_rate + transport_rate, velocity);
  const auto c_bn = linalg::transpose(c_nb);
  return {
    .time = time,
    .attitude = c_nb,
    .velocity = velocity,
    .position = position,
    .body_rate = body_rate,
    .angular_rate = body_rate + (c_bn * (earth_rate + transport_rate)),
    .specific_force = c_bn * (accel - g_n + coriolis),
  };
}

//-------------------------------------------------------------------------------------------------
auto Simulator::next() -> SimulatedSamples {
  ++tick_;
  const auto now = time();
  const auto dt = Seconds{ imu_period_ };

  // IMU: increments over the period from mid-point truth, with the velocity increment resolved in
  // the body frame at the start of the period: rotated back by the body's true rotation to
  // mid-period, not the measured one, which gyro bias and noise corrupt. Second-order accurate.
  const auto mid = truth(now - (imu_period_ / 2));
  const auto true_angle = mid.angular_rate * dt.count();
  const auto delta_angle = true_angle + (config_.gyro_bias * dt.count()) +
                           gaussian3(config_.gyro_noise * std::sqrt(dt.count()));
  const auto delta_velocity =
      (expMatrix(true_angle / 2.) * (mid.specific_force + config_.accel_bias) * dt.count()) +
      gaussian3(config_.accel_noise * std::sqrt(dt.count()));
  auto samples = SimulatedSamples{
    .imu = { .time = now,
             .delta_time = dt,
             .delta_angle = linalg::Vector3<Body>{ delta_angle },
             .delta_velocity = linalg::Vector3<Body>{ delta_velocity },
    },
    .gnss = std::nullopt,
    .gnss_heading = std::nullopt,
    .baro = std::nullopt,
    .mag = std::nullopt,
  };

  if (due(config_.gnss_period)) {
    // Measured at the epoch, delivered (and stamped) after the latency
    const auto epoch = truth(now - toDuration(config_.gnss_delay));
    const auto lever_n = epoch.attitude * config_.antenna;
    const auto antenna = displace(epoch.position, lever_n);
    const auto antenna_velocity =
        epoch.velocity + (epoch.attitude * linalg::cross(epoch.body_rate, config_.antenna));
    samples.gnss = GnssSample{
      .time = now,
      .fix = GnssFix::Fix3D,
      .position = displace(antenna, Vec3{ gaussian(config_.gnss_position_std),
                                          gaussian(config_.gnss_position_std),
                                          gaussian(config_.gnss_height_std) }),
      .velocity = linalg::Vector3<Ned>{ antenna_velocity + gaussian3(config_.gnss_velocity_std) },
      .horizontal_accuracy = config_.gnss_position_std,
      .vertical_accuracy = config_.gnss_height_std,
      .speed_accuracy = config_.gnss_velocity_std,
    };
    const auto baseline_n = epoch.attitude * config_.baseline;
    samples.gnss_heading = GnssHeadingSample{
      .time = now,
      .heading =
          wrapPi(std::atan2(baseline_n(1), baseline_n(0)) + gaussian(config_.gnss_heading_std)),
      .accuracy = config_.gnss_heading_std,
    };
  }

  if (due(config_.baro_period)) {
    const auto state = truth(now);
    samples.baro = BaroSample{
      .time = now,
      .altitude = state.position.altitude + config_.baro_offset + gaussian(config_.baro_noise),
    };
  }

  if (due(config_.mag_period)) {
    const auto state = truth(now);
    samples.mag = MagSample{
      .time = now,
      .field = linalg::Vector3<Body>{ (linalg::transpose(state.attitude) * config_.earth_field) +
                                      config_.mag_bias + gaussian3(config_.mag_noise) },
    };
  }
  return samples;
}

//-------------------------------------------------------------------------------------------------
auto Simulator::time() const -> Timestamp {
  return startTime() + (imu_period_ * static_cast<Timestamp::duration::rep>(tick_));
}

//-------------------------------------------------------------------------------------------------
auto Simulator::due(Seconds period) const -> bool {
  const auto ticks = std::max<std::uint64_t>(
      1, static_cast<std::uint64_t>(std::llround(period / Seconds{ imu_period_ })));
  return (tick_ % ticks) == 0;
}

//-------------------------------------------------------------------------------------------------
auto Simulator::gaussian(double std_dev) -> double {
  return std::normal_distribution<double>{ 0., std_dev }(rng_);
}

//-------------------------------------------------------------------------------------------------
auto Simulator::gaussian3(double std_dev) -> Vec3 {
  return Vec3{ gaussian(std_dev), gaussian(std_dev), gaussian(std_dev) };
}

}  // namespace grape::ekf
