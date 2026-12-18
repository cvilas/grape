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
#include <memory>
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
#include "grape/ekf/rings.h"
#include "grape/ekf/so3.h"
#include "grape/exception.h"
#include "grape/realtime/schedule.h"
#include "grape/realtime/thread.h"
#include "grape/script/script.h"
#include "grape/utils/file_system.h"

//=================================================================================================
// Estimator node. Reads sensor samples from the rings in grape/ekf/rings.h, one per sensor, runs
// the estimator in a real-time thread, and writes each new estimate to the estimate ring, which
// any number of processes can read. Drivers own the sensor rings; the node waits for them.
// grape_ekf_sim stands in for the drivers.
//
// A ring outlives its driver. A driver that restarts continues its ring, and the node reads on. One
// that replaces its ring, or removes it, retires the old one: the node connects to the new one.
// Every second, the node reports the rings whose driver is not running.
//=================================================================================================

namespace {

namespace ekf = grape::ekf;
namespace rings = grape::ekf::rings;
using grape::spmcq::Reader;

std::atomic_flag s_exit = false;  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

void onSignal(int /*signum*/) {
  s_exit.test_and_set();
  s_exit.notify_one();
}

/// Rings are polled at this interval: well below the filter period, so that samples wait little
constexpr auto POLL_INTERVAL = std::chrono::microseconds{ 1000 };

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
/// Connects to the ring for frame type T, past the frames already in it. A ring of another format
/// is a build mismatch, not a race, and ends the node.
/// @return The reader, or std::nullopt if the ring is not there, not ready (its writer is starting)
/// or retired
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
  // A ring outlives its writer: what it holds may be from a driver that has since exited. The
  // estimator wants live samples, so start after the newest.
  static_cast<void>(rings::read<T>(*checked, Reader::Policy::Latest));
  return std::move(checked).value();
}

//-------------------------------------------------------------------------------------------------
/// Connects to the ring for frame type T, retrying until it is there and ready
/// @return The reader, or std::nullopt if asked to exit while waiting
template <rings::Frame T>
auto waitForReader() -> std::optional<Reader> {
  static constexpr auto RETRY_PERIOD = std::chrono::milliseconds{ 100 };
  for (auto waiting = false; !s_exit.test(); waiting = true) {
    if (auto reader = tryConnect<T>()) {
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
template <rings::Frame T>
auto waitForReaderIf(bool used) -> std::optional<Reader> {
  return used ? waitForReader<T>() : std::nullopt;
}

//=================================================================================================
/// A sensor ring that the real-time thread reads, and that the main thread replaces once it is
/// retired. Neither thread waits for the other (a read-copy-update): the real-time thread only
/// loads the active reader, and counts its polls. The main thread connects to the successor,
/// makes it the active reader, and frees the retired one once a poll has ended after the swap.
///
/// Why that is enough: the swap, and the count the main thread reads after it, are sequentially
/// consistent with the real-time thread's load and count. A poll that loaded the retired reader
/// ended either before that count was read, or after, counting past it; every poll after it loads
/// the successor.
template <rings::Frame T>
class Input {
public:
  /// @param reader The ring's reader, or std::nullopt if the sensor is not used
  explicit Input(std::optional<Reader> reader)
    : current_{ reader ? std::make_unique<Reader>(*std::move(reader)) : nullptr }
    , active_{ current_.get() } {
  }

  /// For the real-time thread
  /// @return The reader, or nullptr if the sensor is not used
  [[nodiscard]] auto reader() const -> Reader* {
    return active_.load(std::memory_order_seq_cst);
  }

  /// For the main thread: makes system calls, and allocates. Replaces a retired ring with its
  /// successor, once that is ready, and frees a reader it replaced before.
  /// @param polls The real-time thread's count of polls ended
  /// @return false if the sensor is used and no driver writes to its ring
  auto supervise(const std::atomic<std::uint64_t>& polls) -> bool {
    if (replaced_ && (polls.load(std::memory_order_seq_cst) > replaced_at_)) {
      replaced_.reset();
    }
    if (!current_) {
      return true;
    }
    // Reading current_ while the real-time thread does is safe: it changes only its read position
    if (!replaced_ && current_->isRetired()) {
      if (auto successor = tryConnect<T>()) {
        replaced_ = std::exchange(current_, std::make_unique<Reader>(*std::move(successor)));
        active_.store(current_.get(), std::memory_order_seq_cst);
        replaced_at_ = polls.load(std::memory_order_seq_cst);
        std::println("Connected to the new ring '{}'", rings::Ring<T>::NAME);
      }
    }
    return current_->hasWriter();
  }

  Input(const Input&) = delete;
  Input(Input&&) = delete;
  auto operator=(const Input&) -> Input& = delete;
  auto operator=(Input&&) -> Input& = delete;
  ~Input() = default;

private:
  std::unique_ptr<Reader> current_;   //!< Main thread: the newest reader
  std::unique_ptr<Reader> replaced_;  //!< Main thread: retired, possibly still being read
  std::uint64_t replaced_at_{};       //!< Polls ended when replaced_ was swapped out
  std::atomic<Reader*> active_;       //!< What the real-time thread reads
};

//-------------------------------------------------------------------------------------------------
/// Feeds every unread frame of a ring to consume()
/// @return true if frames were lost because the writer lapped this reader
template <rings::Frame T, typename Consumer>
auto drain(Reader& reader, const Consumer& consume) -> bool {
  while (true) {
    const auto frame = rings::read<T>(reader);
    if (!frame) {
      return frame.error() == Reader::Status::Dropped;
    }
    consume(*frame);
  }
}

//-------------------------------------------------------------------------------------------------
template <rings::Frame T, typename Consumer>
auto drain(const Input<T>& input, const Consumer& consume) -> bool {
  auto* const reader = input.reader();
  return (reader != nullptr) && drain<T>(*reader, consume);
}

//=================================================================================================
/// The estimator between its input and output rings. poll() runs in the real-time thread, and
/// supervise() in one other; the counters may be read from any thread.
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
    lost |= drain(gnss_, push);
    lost |= drain(gnss_heading_, push);
    lost |= drain(baro_, push);
    lost |= drain(mag_, push);
    lost |= drain(imu_, [this](const ekf::ImuSample& sample) { pushImu(sample); });
    if (lost) {
      lost_.fetch_add(1, std::memory_order_relaxed);
    }
    const auto estimate = estimator_.estimate();
    if (estimate && (estimate->time != last_published_)) {
      rings::write(output_, *estimate);
      last_published_ = estimate->time;
    }
    polls_.fetch_add(1, std::memory_order_seq_cst);  // after every read: see Input
  }

  /// Replaces each retired input ring with its successor, once ready, and finds the input rings
  /// that no writer holds. For one thread other than the real-time one (see Input).
  /// @return The names of the input rings whose driver is not running, if any
  auto supervise() -> std::string {
    auto idle = std::string{};
    const auto check = [this, &idle]<rings::Frame T>(Input<T>& input) {
      if (!input.supervise(polls_)) {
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
  std::atomic<std::uint64_t> polls_{ 0 };  //!< Polls ended: see Input
};

//-------------------------------------------------------------------------------------------------
auto loadConfig(const std::string& file_name) -> ekf::Config {
  const auto path = grape::utils::resolveFilePath(file_name);
  if (!path) {
    grape::panic(std::format("Could not find config file '{}'", file_name));
  }
  std::println("Using config file '{}'", path->string());
  return ekf::Config::fromConfig(grape::script::ConfigScript(*path).table());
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
  std::println("lat {:.7f} lon {:.7f} alt {:7.2f} m | roll {:6.1f} pitch {:6.1f} heading {:6.1f} "
               "deg | 1σ horiz {:.2f} m, heading {:.2f} deg | lost {} IMU gaps {}",
               pos.latitude * DEG, pos.longitude * DEG, pos.altitude, euler.roll * DEG,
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
    auto gnss = waitForReaderIf<ekf::GnssSample>(config.gnss.enabled);
    auto gnss_heading = waitForReaderIf<ekf::GnssHeadingSample>(config.gnss_heading.enabled);
    auto baro = waitForReaderIf<ekf::BaroSample>(config.baro.enabled);
    auto mag = waitForReaderIf<ekf::MagSample>(config.mag.fusion != ekf::MagFusion::Disabled);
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
    while (!s_exit.test()) {
      std::this_thread::sleep_for(PRINT_PERIOD);
      if (const auto idle = node.supervise(); !idle.empty()) {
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
