//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>

#include "grape/compiler_attributes.h"
#include "grape/ekf/config.h"
#include "grape/ekf/height_bias_estimator.h"
#include "grape/ekf/imu_down_sampler.h"
#include "grape/ekf/kalman_update.h"
#include "grape/ekf/state.h"
#include "grape/ekf/time_buffer.h"
#include "grape/ekf/types.h"
#include "grape/error.h"

namespace grape::ekf {

//=================================================================================================
/// Health of one aiding source
struct AidStatus {
  bool fusing{ false };                 //!< A measurement was fused within the reset timeout
  double test_ratio{ 0. };              //!< Of the last measurement; above 1 means rejected
  std::uint32_t fused{ 0 };             //!< Measurements fused
  std::uint32_t rejected{ 0 };          //!< Measurements rejected by the innovation gate
  std::uint32_t resets{ 0 };            //!< Times the states it observes were reset to it
  std::optional<Timestamp> last_fused;  //!< Fusion horizon time of the last fusion or reset, if any
};

/// Estimator life cycle
enum class Phase : std::uint8_t {
  Aligning,  //!< Waiting for the vehicle to be still to level the filter. No estimate yet.
  Running,   //!< Navigating
};

/// Estimator health
struct Status {
  Phase phase{ Phase::Aligning };
  Timestamp fusion_time;  //!< The delayed fusion time horizon
  AidStatus gnss_position;
  AidStatus gnss_velocity;
  AidStatus gnss_height;
  AidStatus gnss_heading;
  AidStatus baro;
  AidStatus mag;
  std::uint32_t numerical_failures{ 0 };  //!< Updates abandoned because P lost definiteness
};

//=================================================================================================
/// Error-state extended Kalman filter for inertial navigation aided by GNSS (position, velocity and
/// dual-antenna heading), barometer and magnetometer. A teaching re-implementation of PX4 EKF2:
/// see README.md and docs/.
///
/// Data flow: push samples as they arrive, in any interleaving, each stamped with the time it was
/// valid. IMU samples drive the filter: every complete filter period runs one prediction and the
/// fusion of every aiding sample that has reached the delayed time horizon. estimate() then
/// returns the solution propagated forward to the newest IMU sample.
///
/// Not thread safe. Allocation free after construction.
class Estimator {
public:
  /// @return An estimator, or the reason the configuration is invalid
  [[nodiscard]] static auto create(const Config& config) -> std::expected<Estimator, Error>;

  /// Adds an IMU sample. Samples must be in time order. A sample with a value that is not finite,
  /// or an interval that is not positive, is dropped.
  /// @return true if the filter advanced
  auto push(const ImuSample& sample) -> bool;

  /// Adds an aiding sample. It is buffered until the fusion horizon reaches it, and dropped if it
  /// is not newer than the previous sample of its kind, if a value is not finite, or if its source
  /// is disabled.
  void push(const GnssSample& sample);
  void push(const GnssHeadingSample& sample);
  void push(const BaroSample& sample);
  void push(const MagSample& sample);

  /// @return Solution at the newest IMU sample, or std::nullopt while aligning. Its uncertainty is
  /// that at the fusion horizon, up to max_delay earlier, as PX4 EKF2 reports it. Over that
  /// interval it grows by little more than velocity_std x max_delay in position.
  [[nodiscard]] auto estimate() const -> std::optional<Estimate>;

  /// @return Health and life-cycle information
  [[nodiscard]] auto status() const GRAPE_LIFETIMEBOUND -> const Status& {
    return status_;
  }

  /// @return Nominal state at the fusion horizon (for analysis)
  [[nodiscard]] auto state() const GRAPE_LIFETIMEBOUND -> const NominalState& {
    return state_;
  }

  /// @return Error-state covariance at the fusion horizon (for analysis)
  [[nodiscard]] auto covariance() const GRAPE_LIFETIMEBOUND -> const Covariance& {
    return covariance_;
  }

private:
  explicit Estimator(const Config& config);

  /// A height source and the estimate of its offset from the filter altitude
  struct HeightSource {
    HeightBiasEstimator offset;
    bool reference{ false };    //!< The altitude follows this source: its offset has no variance,
                                //!< nor drift, so it stays fixed
    bool initialised{ false };  //!< Has given a reading
  };
  [[nodiscard]] static auto makeHeightSource(const Config& config, HeightReference source)
      -> HeightSource;

  static constexpr auto IMU_CAPACITY = 128UZ;
  static constexpr auto AID_CAPACITY = 64UZ;

  template <typename Sample>
  using AidBuffer = TimeBuffer<Sample, AID_CAPACITY>;

  /// Accumulates IMU samples while aligning
  struct Alignment {
    Vec3 delta_angle;
    Vec3 delta_velocity;
    Seconds elapsed{ 0. };
  };

  /// Buffers an aiding sample, its time moved back by the sensor's delay
  template <typename Sample>
  void buffer(AidBuffer<Sample>& buffer, Sample sample, bool enabled, Seconds delay);

  void step(const ImuDownSampler::Sample& imu);
  void align(const ImuSample& imu);
  /// Sets the initial state from IMU samples accumulated while still
  void initialise(const Alignment& still);
  void updateOutput();
  void extendOutput();
  void updateStatus();
  [[nodiscard]] auto initialCovariance() const -> Covariance;

  void controlGnss();
  void controlGnssHeading();
  void controlBaro();
  void controlMag();
  void controlPositionHold();
  /// Fuses a height reading. The reference source is fused with its fixed offset; others with
  /// their estimated offset.
  void fuseHeight(HeightSource& source, AidStatus& aid, double measured, const Vec3& point_b,
                  double variance, double gate);

  /// Fuses observations with the given gate and mask, applies the correction, updates status
  /// @return true if fused
  auto fuseAndApply(std::span<const ScalarObservation> observations, double gate,
                    const StateMask& mask, AidStatus& aid) -> bool;
  void applyCorrection(const StateVector& correction);
  void resetHorizontalPosition(const GnssSample& sample, double variance);
  void resetVelocity(const GnssSample& sample, double variance);
  /// Learns the Earth field afresh, and heading too if only the magnetometer observes it
  void resetMag(const Vec3& measured);
  /// Turns heading to agree with the magnetometer
  /// @return Uncertainty of the new heading (rad). If it would be no better than an unknown
  /// heading, std::nullopt: heading is then unchanged.
  auto turnToMagHeading(const Vec3& measured) -> std::optional<double>;
  /// Turns the attitude, and the Earth field with it, about down by `angle` (rad)
  void turnHeading(double angle);
  /// Resets the altitude to agree with an observation from the source `to`, and shifts the other
  /// sources' offsets
  void resetAltitude(const ScalarObservation& obs, const HeightSource& to);
  /// Resets the vertical velocity to zero, as at alignment. For when height is all that observes
  /// it: a wrong one would carry the altitude away again after every altitude reset.
  void resetVerticalVelocity();
  /// @return true if the aid was fused, or reset, within the reset timeout
  [[nodiscard]] auto recentlyFused(const AidStatus& aid) const -> bool;

  Config config_;
  Timestamp::duration max_delay_;  //!< How far the fusion horizon trails the newest IMU sample
  Timestamp::duration min_aid_interval_;  //!< Aiding samples closer than this are dropped
  ImuDownSampler down_sampler_;
  TimeBuffer<ImuDownSampler::Sample, IMU_CAPACITY> imu_buffer_;
  std::optional<Timestamp> last_imu_time_;  //!< Of the newest raw IMU sample accepted
  AidBuffer<GnssSample> gnss_buffer_;
  AidBuffer<GnssHeadingSample> heading_buffer_;
  AidBuffer<BaroSample> baro_buffer_;
  AidBuffer<MagSample> mag_buffer_;

  NominalState state_;            //!< At the fusion horizon
  Covariance covariance_;         //!< At the fusion horizon
  Vec3 angular_rate_;             //!< Bias-corrected body rate at the fusion horizon (rad/s)
  NominalState buffered_output_;  //!< Propagated through the buffered filter samples
  NominalState output_;           //!< Propagated to the newest IMU sample
  Timestamp output_time_;
  Alignment alignment_;
  std::optional<MagSample> last_mag_;  //!< Used to initialise heading and field
  double initial_heading_std_{ 0. };   //!< Heading uncertainty set at alignment (rad)
  Geodetic held_position_;
  HeightSource baro_height_;
  HeightSource gnss_height_;
  Status status_;
};

}  // namespace grape::ekf
