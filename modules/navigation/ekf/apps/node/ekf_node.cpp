//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <numbers>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include "grape/conio/program_options.h"
#include "grape/ekf/config.h"
#include "grape/ekf/estimator.h"
#include "grape/exception.h"
#include "grape/nav_interface/rings.h"
#include "grape/realtime/schedule.h"
#include "grape/realtime/thread.h"
#include "grape/script/script.h"
#include "grape/utils/file_system.h"
#include "grape/wall_clock.h"

//=================================================================================================
// Estimator node. Reads sensor samples from the rings in grape/nav_interface/rings.h, one per
// sensor, runs the estimator in a real-time thread, and writes each new estimate to the estimate
// ring, which any number of processes can read. Drivers own the sensor rings; the node waits for
// them. grape_ekf_sim stands in for the drivers.
//
// Drivers may restart. Each run of a driver has its own ring: the node reads the old one to its
// end, then the new one from its start. Every second, the node reports the rings whose driver is
// not running.
//=================================================================================================

namespace {

namespace ekf = grape::ekf;
namespace rings = grape::nav_interface::rings;
using grape::spmcq::Reader;

std::atomic_flag s_exit = false;

void onSignal(int /*signum*/) {
  s_exit.test_and_set();
}

/// Rings are polled at this interval: well below the filter period, so that samples wait little.
/// But no shorter than needed: on a Raspberry Pi 4, waking up costs more than the filter does.
constexpr auto POLL_INTERVAL = std::chrono::milliseconds{ 2 };

/// Restarted drivers are looked for at this interval. Samples a driver wrote meanwhile are in time
/// to fuse if Config::max_delay exceeds the sensor's delay by more than this.
constexpr auto RECONNECT_INTERVAL = std::chrono::milliseconds{ 50 };

/// Priority of the polling thread, if the process may use real-time scheduling
constexpr auto RT_PRIORITY = 20;

//-------------------------------------------------------------------------------------------------
/// Sensor rings the configuration uses. An unused sensor needs neither ring nor driver.
struct Readers {
  Reader imu;
  std::optional<Reader> gnss;
  std::optional<Reader> gnss_heading;
  std::optional<Reader> baro;
  std::optional<Reader> mag;
};

//-------------------------------------------------------------------------------------------------
/// Connects to the ring for frame type T. A ring of another format is a build mismatch, not a race,
/// and ends the node.
/// @return The reader, or std::nullopt if the ring is not there or not ready (its writer is
/// starting or exiting)
template <rings::Frame T>
auto tryConnect() -> std::optional<Reader> {
  auto reader = Reader::connect(rings::Ring<T>::NAME);
  if (!reader) {
    return std::nullopt;
  }
  auto checked = rings::checkFormat<T>(*std::move(reader));
  if (!checked) {
    grape::panic(std::string{ checked.error().message() });
  }
  return std::move(checked).value();
}

//-------------------------------------------------------------------------------------------------
/// Connects to the ring for frame type T, past the frames already in it, retrying until it is there
/// and ready
/// @return The reader, or std::nullopt if asked to exit while waiting
template <rings::Frame T>
auto waitForReader() -> std::optional<Reader> {
  static constexpr auto RETRY_PERIOD = std::chrono::milliseconds{ 100 };
  for (auto waiting = false; !s_exit.test(); waiting = true) {
    if (auto reader = tryConnect<T>()) {
      // The estimator wants live samples, and a driver that crashed leaves a ring of old ones
      static_cast<void>(rings::read<T>(*reader, Reader::Policy::Latest));
      return reader;
    }
    if (!waiting) {
      std::println("Waiting for ring '{}'..", rings::Ring<T>::NAME);
    }
    std::this_thread::sleep_for(RETRY_PERIOD);
  }
  return std::nullopt;
}

//-------------------------------------------------------------------------------------------------
/// Feeds every unread frame of a ring to consume()
/// @return Why it stopped: Empty, Retired, or Dropped if frames were lost
template <rings::Frame T, typename Consumer>
auto drain(Reader& reader, const Consumer& consume) -> Reader::Status {
  while (true) {
    const auto frame = rings::read<T>(reader);
    if (!frame) {
      return frame.error();
    }
    consume(*frame);
  }
}

//=================================================================================================
/// A sensor ring, read by the real-time thread. Once it has read a retired ring to the end, that
/// thread hands the reader to the main thread, which connects it to the driver's new ring and hands
/// it back. Neither waits for the other: retired_ says whose turn it is.
template <rings::Frame T>
class Input {
public:
  /// @param reader The ring's reader, or std::nullopt if the sensor is not used
  explicit Input(std::optional<Reader> reader) : reader_{ std::move(reader) } {
  }

  /// For the real-time thread. Feeds every unread frame to consume()
  /// @return true if frames were lost because the writer lapped the reader
  template <typename Consumer>
  auto drain(const Consumer& consume) -> bool {
    if (retired_.load(std::memory_order_acquire) || !reader_) {
      return false;
    }
    const auto status = ::drain<T>(*reader_, consume);
    if (status == Reader::Status::Retired) {
      retired_.store(true, std::memory_order_release);
    }
    return status == Reader::Status::Dropped;
  }

  /// For the main thread: makes system calls. Replaces a retired ring with the driver's new one,
  /// if there is one yet. Its frames were all written since the restart, so none are skipped.
  void reconnect() {
    if (!retired_.load(std::memory_order_acquire)) {
      return;
    }
    if (auto successor = tryConnect<T>()) {
      reader_ = std::move(successor);
      retired_.store(false, std::memory_order_release);
      std::println("Connected to the new ring '{}'", rings::Ring<T>::NAME);
    }
  }

  /// For the main thread: makes a system call
  /// @return true if the sensor is used but its driver is not running
  [[nodiscard]] auto isIdle() const -> bool {
    return retired_.load(std::memory_order_acquire) || (reader_ && !reader_->hasWriter());
  }

private:
  std::optional<Reader> reader_;
  std::atomic<bool> retired_{ false };  //!< The main thread's turn to use reader_
};

//=================================================================================================
/// The estimator between its input and output rings. poll() is for the real-time thread, and
/// reconnect() and idleInputs() for one other; the counters may be read from any thread.
class Node {
public:
  Node(ekf::Estimator estimator, Readers readers, grape::spmcq::Writer output)
    : estimator_{ std::move(estimator) }
    , imu_{ std::move(readers.imu) }
    , gnss_{ std::move(readers.gnss) }
    , gnss_heading_{ std::move(readers.gnss_heading) }
    , baro_{ std::move(readers.baro) }
    , mag_{ std::move(readers.mag) }
    , output_{ std::move(output) } {
  }

  /// Feeds every new sample to the estimator, then publishes the estimate if it advanced
  void poll() {
    // Aiding samples first: they must be buffered before the IMU sample that moves the fusion
    // horizon past them
    const auto push = [this](const auto& sample) { estimator_.push(sample); };
    auto lost = false;
    lost |= gnss_.drain(push);
    lost |= gnss_heading_.drain(push);
    lost |= baro_.drain(push);
    lost |= mag_.drain(push);
    lost |= imu_.drain([this](const ekf::ImuSample& sample) { pushImu(sample); });
    if (lost) {
      lost_.fetch_add(1, std::memory_order_relaxed);
    }
    auto estimate = estimator_.estimate();
    if (estimate && (estimate->time != last_published_)) {
      const auto age = std::chrono::steady_clock::now() - estimate->time;
      estimate->utc_time = grape::WallClock::now() - age;
      rings::write(output_, *estimate);
      last_published_ = estimate->time;
    }
  }

  /// Connects to the new rings of drivers that restarted. IMU last, as in poll().
  void reconnect() {
    gnss_.reconnect();
    gnss_heading_.reconnect();
    baro_.reconnect();
    mag_.reconnect();
    imu_.reconnect();
  }

  /// @return The names of the input rings whose driver is not running, if any
  [[nodiscard]] auto idleInputs() const -> std::string {
    auto idle = std::string{};
    const auto check = [&idle]<rings::Frame T>(const Input<T>& input) {
      if (input.isIdle()) {
        idle += std::format(" '{}'", rings::Ring<T>::NAME);
      }
    };
    check(imu_);
    check(gnss_);
    check(gnss_heading_);
    check(baro_);
    check(mag_);
    return idle;
  }

  /// @return Times a reader was lapped and lost frames
  [[nodiscard]] auto lost() const -> std::uint64_t {
    return lost_.load(std::memory_order_relaxed);
  }

  /// @return Gaps in IMU data: from lost frames, or a stalled driver
  [[nodiscard]] auto imuGaps() const -> std::uint64_t {
    return imu_gaps_.load(std::memory_order_relaxed);
  }

private:
  /// The motion over a gap in IMU data is lost, and the covariance does not account for it. The
  /// estimator carries on: GNSS is rejected until the reset timeout, then the states it observes
  /// are reset to it. A robot cannot stop to re-align mid-mission.
  void pushImu(const ekf::ImuSample& sample) {
    // A sample integrates over (time - delta_time, time]. One whole sample missing leaves a gap of
    // delta_time before it; half a sample tells that apart from timing jitter.
    static constexpr auto HALF = 0.5;
    if (last_imu_ && ((sample.time - sample.delta_time) - *last_imu_ > sample.delta_time * HALF)) {
      imu_gaps_.fetch_add(1, std::memory_order_relaxed);
    }
    last_imu_ = sample.time;
    static_cast<void>(estimator_.push(sample));
  }

  ekf::Estimator estimator_;
  Input<ekf::ImuSample> imu_;
  Input<ekf::GnssSample> gnss_;
  Input<ekf::GnssHeadingSample> gnss_heading_;
  Input<ekf::BaroSample> baro_;
  Input<ekf::MagSample> mag_;
  grape::spmcq::Writer output_;
  std::optional<ekf::Timestamp> last_imu_;
  ekf::Timestamp last_published_;
  std::atomic<std::uint64_t> lost_{ 0 };
  std::atomic<std::uint64_t> imu_gaps_{ 0 };
};

//-------------------------------------------------------------------------------------------------
auto loadConfig(const std::string& file_name) -> ekf::Config {
  const auto path = grape::utils::resolveFilePath(file_name);
  if (!path) {
    grape::panic(std::format("Could not find config file '{}'", file_name));
  }
  std::println("Using config file '{}'", path->string());
  return ekf::Config::fromConfig(grape::script::ConfigScript::fromFile(*path).table());
}

//-------------------------------------------------------------------------------------------------
/// Real-time scheduling needs privileges (see grape/realtime/schedule.h): without them, the node
/// runs with normal scheduling
auto setupRealtime() -> bool {
  const auto scheduled = grape::realtime::setSchedule(
      { .policy = grape::realtime::Schedule::Policy::Realtime, .priority = RT_PRIORITY });
  if (!scheduled) {
    std::println("Real-time scheduling unavailable: {}. Continuing..", scheduled.error().message());
  }
  return true;
}

//-------------------------------------------------------------------------------------------------
void printEstimate(const ekf::Estimate& est, const Node& node) {
  static constexpr auto DEG = 180. / std::numbers::pi;
  const auto euler = ekf::eulerAngles(est.attitude.matrix());
  const auto& pos = est.position;
  const auto& pos_std = est.position_std.coordinates();
  std::println(
      "[{}] lat {:.7f} lon {:.7f} alt {:7.2f} m | roll {:6.1f} pitch {:6.1f} heading {:6.1f} "
      "deg | 1σ horiz {:.2f} m, heading {:.2f} deg | lost {} IMU gaps {}",
      est.utc_time, pos.latitude * DEG, pos.longitude * DEG, pos.altitude, euler.roll * DEG,
      euler.pitch * DEG, euler.yaw * DEG, std::hypot(pos_std(0), pos_std(1)),
      est.attitude_std.coordinates()(2) * DEG, node.lost(), node.imuGaps());
}

}  // namespace

//-------------------------------------------------------------------------------------------------
auto main(int argc, const char* argv[]) -> int {
  try {
    const auto args =
        grape::conio::ProgramDescription("Runs the estimator on samples from sensor rings")
            .declareOption<std::string>("config", "Estimator configuration file", "ekf/ekf.lua")
            .parse(argc, argv);
    std::ignore = signal(SIGINT, onSignal);
    std::ignore = signal(SIGTERM, onSignal);

    const auto config = loadConfig(args.get<std::string>("config"));
    auto estimator = ekf::Estimator::create(config);
    if (!estimator) {
      grape::panic(std::string{ estimator.error().message() });
    }

    // Every enabled source, before the estimator starts
    auto imu = waitForReader<ekf::ImuSample>();
    auto gnss = config.gnss.enabled ? waitForReader<ekf::GnssSample>() : std::nullopt;
    auto gnss_heading =
        config.gnss_heading.enabled ? waitForReader<ekf::GnssHeadingSample>() : std::nullopt;
    auto baro = config.baro.enabled ? waitForReader<ekf::BaroSample>() : std::nullopt;
    auto mag = (config.mag.fusion != ekf::MagFusion::Disabled) ? waitForReader<ekf::MagSample>() :
                                                                 std::nullopt;
    if (s_exit.test() || !imu) {
      return EXIT_SUCCESS;  // asked to exit while waiting
    }
    auto output = rings::createWriter<ekf::Estimate>();
    if (!output) {
      grape::panic(std::string{ output.error().message() });
    }
    auto node = Node{ *std::move(estimator),
                      Readers{
                          .imu = *std::move(imu),
                          .gnss = std::move(gnss),
                          .gnss_heading = std::move(gnss_heading),
                          .baro = std::move(baro),
                          .mag = std::move(mag),
                      },
                      std::move(output).value() };
    // The main thread watches the output like any other reader would
    auto monitor = waitForReader<ekf::Estimate>();
    if (!monitor) {
      return EXIT_SUCCESS;
    }

    auto thread = grape::realtime::Thread({
        .setup = setupRealtime,
        .process = [&node] -> bool {
          node.poll();
          return true;
        },
        .teardown = [] {},
        .interval = POLL_INTERVAL,
        .name = "ekf_node",
    });
    thread.start();
    // After the thread starts, so that its stack is locked too. Locking first would make creating
    // the thread fail if the stack exceeds the lock limit (ulimit -l); this way the node runs on.
    if (const auto locked = grape::realtime::lockMemory(); !locked) {
      std::println("Memory not locked: {}. Continuing..", locked.error().message());
    }
    std::println("Running. Press ctrl-c to exit.");

    static constexpr auto PRINT_PERIOD = std::chrono::seconds{ 1 };
    auto next_print = std::chrono::steady_clock::now() + PRINT_PERIOD;
    while (!s_exit.test()) {
      std::this_thread::sleep_for(RECONNECT_INTERVAL);
      node.reconnect();
      const auto now = std::chrono::steady_clock::now();
      if (now < next_print) {
        continue;
      }
      next_print = now + PRINT_PERIOD;
      if (const auto idle = node.idleInputs(); !idle.empty()) {
        std::println("No driver writing to{}", idle);
      }
      // The newest of the estimates written since the last look, if any
      auto estimate = std::optional<ekf::Estimate>{};
      static_cast<void>(drain<ekf::Estimate>(
          *monitor, [&estimate](const ekf::Estimate& est) { estimate = est; }));
      if (estimate) {
        printEstimate(*estimate, node);
      } else {
        std::println("No new estimate: aligning (keep still), or no IMU data | lost {} IMU gaps {}",
                     node.lost(), node.imuGaps());
      }
    }
    thread.stop();
    return EXIT_SUCCESS;
  } catch (...) {
    grape::Exception::print();
    return EXIT_FAILURE;
  }
}
