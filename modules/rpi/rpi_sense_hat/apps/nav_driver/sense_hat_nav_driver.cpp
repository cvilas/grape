//=================================================================================================
// Copyright (C) 2027 GRAPE Contributors
//=================================================================================================

#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <print>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "conversions.h"
#include "grape/compiler_attributes.h"
#include "grape/conio/program_options.h"
#include "grape/exception.h"
#include "grape/nav_interface/atmosphere.h"
#include "grape/nav_interface/rings.h"
#include "grape/nav_interface/types.h"
#include "grape/realtime/schedule.h"
#include "grape/realtime/thread.h"
#include "grape/rpi/sense_hat/inertial_sensor.h"
#include "grape/rpi/sense_hat/pressure_sensor.h"
#include "hard_iron.h"
#include "nav_display.h"

//=================================================================================================
// Writes Sense HAT samples into the sensor rings (grape/nav_interface/rings.h), for a state
// estimator such as grape_ekf_node to read.
//
// A real-time thread reads the IMU and magnetometer. The main thread reads the barometer, which may
// block for tens of milliseconds, updates the optional display, and reports sample rates every
// second.
//=================================================================================================

namespace {

namespace nav_interface = grape::nav_interface;
namespace rings = grape::nav_interface::rings;
namespace sense_hat = grape::rpi::sense_hat;
using Clock = std::chrono::steady_clock;

std::atomic_flag s_exit = false;

void onSignal(int /*signum*/) {
  s_exit.test_and_set();
}

/// Slightly shorter than the IMU's sample period (476 Hz), so that no sample is missed
constexpr auto IMU_POLL_INTERVAL = std::chrono::microseconds{ 2000 };

/// A reading stands for the motion since the previous one, up to this long: enough to bridge an I2C
/// transfer that hangs. Ignoring the motion meanwhile would leave a lasting attitude error. The
/// rest of a longer interval is left as a gap between samples, for the estimator to detect.
constexpr auto MAX_IMU_INTERVAL = std::chrono::milliseconds{ 50 };

/// Slightly shorter than the barometer's sample period (25 Hz)
constexpr auto BARO_POLL_INTERVAL = std::chrono::milliseconds{ 30 };

/// Above an estimator's: a late IMU read loses data, a late estimator only lags
constexpr auto RT_PRIORITY = 30;

//-------------------------------------------------------------------------------------------------
template <rings::Frame T>
auto createWriter() -> grape::spmcq::Writer {
  auto writer = rings::createWriter<T>();
  if (!writer) {
    grape::panic(std::string{ writer.error().message() });
  }
  return std::move(writer).value();
}

//=================================================================================================
/// Reads the IMU and magnetometer into their rings. poll() is for the real-time thread. The
/// counters may be read from any thread, and the hard-iron fit once that thread has stopped.
class ImuDriver {
public:
  /// @param mag_offset Hard-iron offset to subtract from the magnetometer (T)
  explicit ImuDriver(const sense_hat::BodyVector& mag_offset) : mag_offset_{ mag_offset } {
  }

  void poll() {
    const auto reading = sensor_.read();
    if (!reading) {
      errors_.fetch_add(1, std::memory_order_relaxed);
      return;
    }
    const auto time = reading->timestamp;
    if (reading->inertial_updated) {
      const auto interval = std::min<Clock::duration>(time - last_imu_time_, MAX_IMU_INTERVAL);
      rings::write(imu_, nav_interface::ImuSample::fromRates(
                             time, interval, sense_hat::angularRate(reading->gyro),
                             sense_hat::specificForce(reading->accel)));
      last_imu_time_ = time;
      imu_count_.fetch_add(1, std::memory_order_relaxed);
    }
    if (reading->mag_updated) {
      const auto field = sense_hat::magneticField(reading->mag);
      rings::write(mag_, nav_interface::MagSample{ .time = time, .field = field - mag_offset_ });
      hard_iron_.update(field);
      mag_count_.fetch_add(1, std::memory_order_relaxed);
    }
  }

  [[nodiscard]] auto imuCount() const -> std::uint64_t {
    return imu_count_.load(std::memory_order_relaxed);
  }
  [[nodiscard]] auto magCount() const -> std::uint64_t {
    return mag_count_.load(std::memory_order_relaxed);
  }
  [[nodiscard]] auto errors() const -> std::uint64_t {
    return errors_.load(std::memory_order_relaxed);
  }
  [[nodiscard]] auto hardIron() const GRAPE_LIFETIMEBOUND -> const sense_hat::HardIronFit& {
    return hard_iron_;
  }

private:
  sense_hat::InertialSensor sensor_{ {} };
  grape::spmcq::Writer imu_{ createWriter<nav_interface::ImuSample>() };
  grape::spmcq::Writer mag_{ createWriter<nav_interface::MagSample>() };
  sense_hat::BodyVector mag_offset_;
  sense_hat::HardIronFit hard_iron_;
  Clock::time_point last_imu_time_{ Clock::now() };
  std::atomic<std::uint64_t> imu_count_{ 0 };
  std::atomic<std::uint64_t> mag_count_{ 0 };
  std::atomic<std::uint64_t> errors_{ 0 };
};

//-------------------------------------------------------------------------------------------------
/// Parses the hard-iron offset from the command line: body axes, in µT
auto toMagOffset(const std::vector<double>& microtesla) -> sense_hat::BodyVector {
  if (microtesla.size() != 3UZ) {
    grape::panic("mag_offset must have three values");
  }
  return sense_hat::BodyVector{ microtesla.at(0), microtesla.at(1), microtesla.at(2) } /
         sense_hat::TESLA_TO_MICROTESLA;
}

//-------------------------------------------------------------------------------------------------
/// Without the privileges for real-time scheduling (see grape/realtime/schedule.h), the driver runs
/// with normal scheduling
auto setupRealtime() -> bool {
  const auto scheduled = grape::realtime::setSchedule(
      { .policy = grape::realtime::Schedule::Policy::Realtime, .priority = RT_PRIORITY });
  if (!scheduled) {
    std::println("Real-time scheduling unavailable: {}. Continuing..", scheduled.error().message());
  }
  return true;
}

}  // namespace

//-------------------------------------------------------------------------------------------------
auto main(int argc, const char* argv[]) -> int {
  try {
    const auto args =
        grape::conio::ProgramDescription("Writes Sense HAT samples to the navigation sensor rings")
            .declareOption<std::vector<double>>(
                "mag_offset", "Magnetometer hard-iron offset x,y,z (µT), as printed on exit",
                { 0., 0., 0. })
            .declareOption<bool>("display", "Show attitude estimates on the LED matrix", false)
            .parse(argc, argv);
    std::ignore = signal(SIGINT, onSignal);
    std::ignore = signal(SIGTERM, onSignal);

    auto imu_driver = ImuDriver{ toMagOffset(args.get<std::vector<double>>("mag_offset")) };
    const auto baro_sensor = sense_hat::PressureSensor{ {} };
    auto baro = createWriter<nav_interface::BaroSample>();

    auto display = std::optional<sense_hat::NavDisplay>{};
    if (args.get<bool>("display")) {
      display.emplace();
    }

    auto thread = grape::realtime::Thread({
        .setup = setupRealtime,
        .process = [&imu_driver] -> bool {
          imu_driver.poll();
          return true;
        },
        .teardown = [] {},
        .interval = IMU_POLL_INTERVAL,
        .name = "sense_hat_imu",
    });
    thread.start();
    // After the thread starts, so that its stack is locked too
    if (const auto locked = grape::realtime::lockMemory(); !locked) {
      std::println("Memory not locked: {}. Continuing..", locked.error().message());
    }
    std::println("Running. Press ctrl-c to exit.");

    static constexpr auto PRINT_PERIOD = std::chrono::seconds{ 1 };
    auto next_print = Clock::now() + PRINT_PERIOD;
    auto last_imu_count = std::uint64_t{ 0 };
    auto last_mag_count = std::uint64_t{ 0 };
    auto baro_count = 0;
    auto baro_errors = 0;
    while (!s_exit.test()) {
      if (const auto reading = baro_sensor.read()) {
        static constexpr auto PASCALS_PER_HPA = 100.;
        const auto pressure = PASCALS_PER_HPA * static_cast<double>(reading->pressure_hpa);
        rings::write(baro, nav_interface::BaroSample{
                               .time = reading->timestamp,
                               .altitude = nav_interface::pressureAltitude(pressure),
                           });
        ++baro_count;
      } else {
        ++baro_errors;
      }
      if (display) {
        display->update();
      }
      if (Clock::now() >= next_print) {
        next_print += PRINT_PERIOD;
        const auto imu_count = imu_driver.imuCount();
        const auto mag_count = imu_driver.magCount();
        std::println("Samples/s: IMU {}, magnetometer {}, barometer {} | read errors: IMU {}, "
                     "barometer {}",
                     imu_count - last_imu_count, mag_count - last_mag_count, baro_count,
                     imu_driver.errors(), baro_errors);
        last_imu_count = imu_count;
        last_mag_count = mag_count;
        baro_count = 0;
      }
      std::this_thread::sleep_for(BARO_POLL_INTERVAL);
    }
    thread.stop();

    if (const auto offset = imu_driver.hardIron().offset()) {
      const auto microtesla = offset->coordinates() * sense_hat::TESLA_TO_MICROTESLA;
      std::println("If the board was turned through all orientations, next time run with "
                   "--mag_offset={:.1f},{:.1f},{:.1f}",
                   microtesla(0), microtesla(1), microtesla(2));
    }
    return EXIT_SUCCESS;
  } catch (...) {
    grape::Exception::print();
    return EXIT_FAILURE;
  }
}
