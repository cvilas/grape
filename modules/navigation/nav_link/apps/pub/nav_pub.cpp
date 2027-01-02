//=================================================================================================
// Copyright (C) 2027 GRAPE Contributors
//=================================================================================================

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <print>
#include <string>
#include <thread>
#include <tuple>

#include "../estimate_topic.h"
#include "grape/conio/program_options.h"
#include "grape/exception.h"
#include "grape/ipc/config.h"
#include "grape/ipc/entity_id.h"
#include "grape/ipc/error.h"
#include "grape/ipc/match.h"
#include "grape/ipc/publisher.h"
#include "grape/ipc/session.h"
#include "grape/nav_interface/estimate_monitor.h"
#include "grape/nav_interface/types.h"

//=================================================================================================
// Publishes state estimates on the network. Reads the estimate ring (see
// grape/nav_interface/rings.h). Estimators run at hundreds of Hz: to spare the network, only the
// newest estimate is sent, at a lower rate. nav_sub.cpp is the other end.
//=================================================================================================

namespace {

std::atomic_flag s_exit = false;

void onSignal(int /*signum*/) {
  s_exit.test_and_set();
}

}  // namespace

//-------------------------------------------------------------------------------------------------
auto main(int argc, const char* argv[]) -> int {
  try {
    static constexpr auto DEFAULT_RATE = std::uint16_t{ 50 };
    const auto args =
        grape::conio::ProgramDescription("Publishes state estimates on the network")
            .declareOption<std::string>("topic", "Topic name",
                                        grape::nav_link::EstimateTopic::DEFAULT_NAME)
            .declareOption<std::uint16_t>("rate", "Estimates per second, at most", DEFAULT_RATE)
            .parse(argc, argv);
    const auto rate = args.get<std::uint16_t>("rate");
    if (rate == 0U) {
      grape::panic("--rate must be at least 1");
    }
    std::ignore = signal(SIGINT, onSignal);
    std::ignore = signal(SIGTERM, onSignal);

    grape::ipc::init({ .scope = grape::ipc::Config::Scope::Network });
    const auto topic = args.get<std::string>("topic");
    const auto publisher = grape::ipc::Publisher(
        grape::nav_link::EstimateTopic{ .name = topic }, [](const grape::ipc::Match& match) {
          std::println("{} {}", toString(match.status), toString(match.remote_entity));
        });
    std::println("Publishing on '{}'. Press ctrl-c to exit.", topic);

    const auto period = std::chrono::nanoseconds{ std::chrono::seconds{ 1 } } / rate;
    auto estimates = grape::nav_interface::EstimateMonitor{};
    auto last_sent = grape::nav_interface::Timestamp{};
    for (auto next = std::chrono::steady_clock::now(); !s_exit.test(); next += period) {
      std::this_thread::sleep_until(next);
      const auto estimate = estimates.latest();
      if (!estimate || (estimate->time == last_sent)) {
        continue;
      }
      last_sent = estimate->time;
      if (const auto sent = publisher.publish(*estimate); !sent) {
        std::println("{}", toString(sent.error()));
      }
    }
    return EXIT_SUCCESS;
  } catch (...) {
    grape::Exception::print();
    return EXIT_FAILURE;
  }
}
