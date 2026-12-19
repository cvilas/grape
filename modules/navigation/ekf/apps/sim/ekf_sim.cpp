//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <print>
#include <string>
#include <thread>
#include <utility>

#include "grape/ekf/rings.h"
#include "grape/ekf/simulation.h"
#include "grape/exception.h"

//=================================================================================================
// Stands in for sensor drivers: writes the simulated flight of grape/ekf/simulation.h into the
// sensor rings (grape/ekf/rings.h) in real time, for grape_ekf_node to read. The vehicle is still
// for the first seconds: start the node before this, so that it can align.
//=================================================================================================

namespace {

namespace ekf = grape::ekf;
namespace rings = grape::ekf::rings;

std::atomic_flag s_exit = false;  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

void onSignal(int /*signum*/) {
  s_exit.test_and_set();
}

//-------------------------------------------------------------------------------------------------
template <rings::Frame T>
auto create() -> grape::spmcq::Writer {
  auto writer = rings::createWriter<T>();
  if (!writer) {
    grape::panic(std::string{ writer.error().message() });
  }
  return std::move(writer).value();
}

}  // namespace

//-------------------------------------------------------------------------------------------------
auto main() -> int {
  try {
    std::ignore = signal(SIGINT, onSignal);
    std::ignore = signal(SIGTERM, onSignal);

    auto imu = create<ekf::ImuSample>();
    auto gnss = create<ekf::GnssSample>();
    auto gnss_heading = create<ekf::GnssHeadingSample>();
    auto baro = create<ekf::BaroSample>();
    auto mag = create<ekf::MagSample>();

    auto sim = ekf::Simulator{ ekf::SimulationConfig{} };
    // Simulation time starts at Simulator::startTime(). Shifted to now, sample times are on the
    // monotonic clock, as a real driver's are.
    const auto start = std::chrono::steady_clock::now();
    const auto offset = start - ekf::Simulator::startTime();
    const auto shifted = [offset](auto sample) {
      sample.time += offset;
      return sample;
    };
    std::println("Writing simulated sensor samples. Press ctrl-c to exit.");

    while (!s_exit.test()) {
      const auto samples = sim.next();
      std::this_thread::sleep_until(start + (sim.time() - ekf::Simulator::startTime()));
      if (samples.gnss) {
        rings::write(gnss, shifted(*samples.gnss));
      }
      if (samples.gnss_heading) {
        rings::write(gnss_heading, shifted(*samples.gnss_heading));
      }
      if (samples.baro) {
        rings::write(baro, shifted(*samples.baro));
      }
      if (samples.mag) {
        rings::write(mag, shifted(*samples.mag));
      }
      rings::write(imu, shifted(samples.imu));
    }
    return EXIT_SUCCESS;
  } catch (...) {
    grape::Exception::print();
    return EXIT_FAILURE;
  }
}
