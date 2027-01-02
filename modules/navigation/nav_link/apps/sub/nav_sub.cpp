//=================================================================================================
// Copyright (C) 2027 GRAPE Contributors
//=================================================================================================

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <expected>
#include <print>
#include <string>
#include <thread>
#include <tuple>
#include <utility>

#include "../estimate_topic.h"
#include "grape/conio/program_options.h"
#include "grape/exception.h"
#include "grape/ipc/config.h"
#include "grape/ipc/entity_id.h"
#include "grape/ipc/error.h"
#include "grape/ipc/match.h"
#include "grape/ipc/raw_subscriber.h"
#include "grape/ipc/session.h"
#include "grape/ipc/subscriber.h"
#include "grape/nav_interface/rings.h"
#include "grape/nav_interface/types.h"
#include "grape/wall_clock.h"

//=================================================================================================
// Receives state estimates from nav_pub.cpp on another host, and writes them to this host's
// estimate ring (see grape/nav_interface/rings.h), timed on this host's clock. Displays, planners
// and others read that ring as if the estimator ran here.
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
    const auto args = grape::conio::ProgramDescription("Receives state estimates from another host")
                          .declareOption<std::string>("topic", "Topic name",
                                                      grape::nav_link::EstimateTopic::DEFAULT_NAME)
                          .parse(argc, argv);
    std::ignore = signal(SIGINT, onSignal);
    std::ignore = signal(SIGTERM, onSignal);

    namespace rings = grape::nav_interface::rings;
    using grape::nav_interface::Estimate;
    auto output = rings::createWriter<Estimate>();
    if (!output) {
      grape::panic(std::string{ output.error().message() });
    }
    auto writer = std::move(output).value();

    grape::ipc::init({ .scope = grape::ipc::Config::Scope::Network });
    const auto topic = args.get<std::string>("topic");
    // Messages arrive on a single IPC thread, the ring's only writer
    const auto subscriber = grape::ipc::Subscriber(
        grape::nav_link::EstimateTopic{ .name = topic },
        [&writer](const std::expected<Estimate, grape::ipc::Error>& message,
                  const grape::ipc::SampleInfo& info) {
          if (!message) {
            std::println("{} (from {})", toString(message.error()), toString(info.publisher));
            return;
          }
          auto estimate = *message;
          estimate.time = grape::nav_link::toLocalTime(estimate.utc_time, grape::WallClock::now(),
                                                       std::chrono::steady_clock::now());
          rings::write(writer, estimate);
        },
        [](const grape::ipc::Match& match) {
          std::println("{} {}", toString(match.status), toString(match.remote_entity));
        });
    std::println("Listening on '{}'. Press ctrl-c to exit.", topic);

    static constexpr auto EXIT_CHECK_PERIOD = std::chrono::milliseconds{ 100 };
    while (!s_exit.test()) {
      std::this_thread::sleep_for(EXIT_CHECK_PERIOD);
    }
    return EXIT_SUCCESS;
  } catch (...) {
    grape::Exception::print();
    return EXIT_FAILURE;
  }
}
