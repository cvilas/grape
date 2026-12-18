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

/// Missing IMU data longer than this restarts the estimator. The rotation and velocity change over
/// the gap are lost, and the covariance does not account for them: a filter that has lost track
/// must say so, rather than report a confident wrong answer.
constexpr auto MAX_IMU_GAP = ekf::Seconds{ 0.1 };

//-------------------------------------------------------------------------------------------------
/// Sensor rings the configuration uses. An unused sensor needs neither ring nor driver.
struct Inputs {
  Reader imu;
  std::optional<Reader> gnss;
  std::optional<Reader> gnss_heading;
  std::optional<Reader> baro;
  std::optional<Reader> mag;
};

//-------------------------------------------------------------------------------------------------
/// Waits for a driver to create its ring
/// @return false if asked to exit while waiting
auto waitForRing(std::string_view name) -> bool {
  static constexpr auto RETRY_PERIOD = std::chrono::milliseconds{ 100 };
  if (!Reader::exists(name)) {
    std::println("Waiting for ring '{}'..", name);
  }
  while (!Reader::exists(name)) {
    if (s_exit.test()) {
      return false;
    }
    std::this_thread::sleep_for(RETRY_PERIOD);
  }
  return true;
}

//-------------------------------------------------------------------------------------------------
template <rings::Frame T>
auto connect() -> Reader {
  auto reader = rings::connectReader<T>();
  if (!reader) {
    grape::panic(std::string{ reader.error().message() });
  }
  return std::move(reader).value();
}

//-------------------------------------------------------------------------------------------------
template <rings::Frame T>
auto connectIf(bool used) -> std::optional<Reader> {
  return used ? std::optional{ connect<T>() } : std::nullopt;
}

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

//=================================================================================================
/// The estimator between its input and output rings. poll() runs in the real-time thread; the
/// counters may be read from any thread.
class Node {
public:
  Node(const ekf::Estimator& estimator, Inputs inputs, grape::spmcq::Writer output)
    : fresh_{ estimator }
    , estimator_{ estimator }
    , inputs_{ std::move(inputs) }
    , output_{ std::move(output) } {
  }

  /// Feeds every new sample to the estimator, then publishes the estimate if it advanced
  void poll() {
    // Aiding samples first: they must be buffered before the IMU sample that moves the fusion
    // horizon past them
    const auto push = [this](const auto& sample) { estimator_.push(sample); };
    auto lost = false;
    lost |= inputs_.gnss && drain<ekf::GnssSample>(*inputs_.gnss, push);
    lost |= inputs_.gnss_heading && drain<ekf::GnssHeadingSample>(*inputs_.gnss_heading, push);
    lost |= inputs_.baro && drain<ekf::BaroSample>(*inputs_.baro, push);
    lost |= inputs_.mag && drain<ekf::MagSample>(*inputs_.mag, push);
    lost |= drain<ekf::ImuSample>(inputs_.imu,
                                  [this](const ekf::ImuSample& sample) { pushImu(sample); });
    if (lost) {
      lost_.fetch_add(1, std::memory_order_relaxed);
    }
    const auto estimate = estimator_.estimate();
    if (estimate && (estimate->time != last_published_)) {
      rings::write(output_, *estimate);
      last_published_ = estimate->time;
    }
  }

  /// @return Times a reader was lapped and lost frames
  [[nodiscard]] auto lost() const -> std::uint64_t {
    return lost_.load(std::memory_order_relaxed);
  }

  /// @return Times the estimator restarted after a gap in IMU data
  [[nodiscard]] auto restarts() const -> std::uint64_t {
    return restarts_.load(std::memory_order_relaxed);
  }

private:
  void pushImu(const ekf::ImuSample& sample) {
    // A sample integrates over (time - delta_time, time]: anything before that since the previous
    // sample is missing
    if (last_imu_ && ((sample.time - sample.delta_time) - *last_imu_ > MAX_IMU_GAP)) {
      estimator_ = fresh_;  // a copy: no allocation in the real-time thread
      restarts_.fetch_add(1, std::memory_order_relaxed);
    }
    last_imu_ = sample.time;
    static_cast<void>(estimator_.push(sample));
  }

  ekf::Estimator fresh_;  //!< As created: restarts begin from here
  ekf::Estimator estimator_;
  Inputs inputs_;
  grape::spmcq::Writer output_;
  std::optional<ekf::Timestamp> last_imu_;
  ekf::Timestamp last_published_;
  std::atomic<std::uint64_t> lost_{ 0 };
  std::atomic<std::uint64_t> restarts_{ 0 };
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
               "deg | 1σ horiz {:.2f} m, heading {:.2f} deg | lost {} restarts {}",
               pos.latitude * DEG, pos.longitude * DEG, pos.altitude, euler.roll * DEG,
               euler.pitch * DEG, euler.yaw * DEG, std::hypot(pos_std(0), pos_std(1)),
               est.attitude_std.coordinates()(2) * DEG, node.lost(), node.restarts());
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
    const auto estimator = ekf::Estimator::create(config);
    if (!estimator) {
      grape::panic(std::string{ estimator.error().message() });
    }

    const auto mag_used = (config.mag.fusion != ekf::MagFusion::Disabled);
    for (const auto& [name, used] : {
             std::pair{ rings::Ring<ekf::ImuSample>::NAME, true },
             std::pair{ rings::Ring<ekf::GnssSample>::NAME, config.gnss.enabled },
             std::pair{ rings::Ring<ekf::GnssHeadingSample>::NAME, config.gnss_heading.enabled },
             std::pair{ rings::Ring<ekf::BaroSample>::NAME, config.baro.enabled },
             std::pair{ rings::Ring<ekf::MagSample>::NAME, mag_used },
         }) {
      if (used && !waitForRing(name)) {
        return EXIT_SUCCESS;
      }
    }
    auto output = rings::createWriter<ekf::Estimate>();
    if (!output) {
      grape::panic(std::string{ output.error().message() });
    }
    auto node =
        Node{ *estimator,
              Inputs{
                  .imu = connect<ekf::ImuSample>(),
                  .gnss = connectIf<ekf::GnssSample>(config.gnss.enabled),
                  .gnss_heading = connectIf<ekf::GnssHeadingSample>(config.gnss_heading.enabled),
                  .baro = connectIf<ekf::BaroSample>(config.baro.enabled),
                  .mag = connectIf<ekf::MagSample>(mag_used),
              },
              std::move(output).value() };
    // The main thread watches the output like any other reader would
    auto monitor = connect<ekf::Estimate>();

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
    auto last_printed = std::optional<ekf::Timestamp>{};
    while (!s_exit.test()) {
      std::this_thread::sleep_for(PRINT_PERIOD);
      // Latest re-reads the newest frame: a new estimate is one with a new time
      const auto estimate =
          rings::read<ekf::Estimate>(monitor, grape::spmcq::Reader::Policy::Latest);
      if (estimate && (estimate->time != last_printed)) {
        printEstimate(*estimate, node);
        last_printed = estimate->time;
      } else {
        std::println("No new estimate: aligning (keep still), or no IMU data | lost {} restarts {}",
                     node.lost(), node.restarts());
      }
    }
    thread.stop();
    return EXIT_SUCCESS;
  } catch (...) {
    grape::Exception::print();
    return EXIT_FAILURE;
  }
}
