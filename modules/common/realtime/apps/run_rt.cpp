//=================================================================================================
// Copyright (C) 2018 GRAPE Contributors
//=================================================================================================

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <expected>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <unistd.h>

#include "grape/conio/program_options.h"
#include "grape/error.h"
#include "grape/exception.h"
#include "grape/realtime/schedule.h"

//=================================================================================================
/// Runs an application with real-time (SCHED_FIFO) priority and, optionally, CPU affinity.
/// usage:
/// grape_run_rt [--priority=<1-99>] [--cpus=<list,of,cpus>] -- <appln> <appln options>
///
/// Requires `setcap cap_sys_nice=ep` on this executable, which lets it set real-time priority
/// without root. The application it runs does not inherit the capability.
auto main(int argc, char* argv[]) -> int {
  try {
    static constexpr auto MIN_PRIORITY = 1;
    static constexpr auto MAX_PRIORITY = 99;
    static constexpr auto DEFAULT_PRIORITY = std::uint8_t{ 20 };
    const auto args =
        grape::conio::ProgramDescription("Runs an application with real-time priority")
            .declareOption<std::uint8_t>("priority", "Real-time priority [1-99]", DEFAULT_PRIORITY)
            .declareOption<std::vector<unsigned int>>("cpus", "CPUs to run on. Empty for any", {})
            .parse(argc, argv);
    const auto app_args = args.rest().subspan(1);
    if (app_args.empty()) {
      std::println(stderr, "No application specified. Usage: {} [options] -- <app> <app options>",
                   args.rest().front());
      return EXIT_FAILURE;
    }
    const auto priority = args.get<std::uint8_t>("priority");
    if (priority < MIN_PRIORITY or priority > MAX_PRIORITY) {
      std::println(stderr, "Priority {} is outside [{}, {}]", priority, MIN_PRIORITY, MAX_PRIORITY);
      return EXIT_FAILURE;
    }

    const auto cpus = args.get<std::vector<unsigned int>>("cpus");
    if (not cpus.empty()) {
      const auto cpu_set_err = grape::realtime::setCpuAffinity(cpus);
      if (not cpu_set_err) {
        std::println(stderr, "Could not set CPU affinity: {}", cpu_set_err.error().message());
        return EXIT_FAILURE;
      }
      std::println(stderr, "Assigned CPU: {}", cpus);
    }

    const auto is_scheduled = grape::realtime::setSchedule(
        { .policy = grape::realtime::Schedule::Policy::Realtime, .priority = priority });
    if (not is_scheduled) {
      std::println(stderr, "Could not set RT schedule: {}", is_scheduled.error().message());
      return EXIT_FAILURE;
    }
    std::println(stderr, "Assigned RT priority: {}", priority);

    // drop privileges
    if (setuid(getuid()) == -1) {
      // NOLINTNEXTLINE(concurrency-mt-unsafe)
      std::println(stderr, "Setuid failed: {}", std::strerror(errno));
      return EXIT_FAILURE;
    }

    auto app_argv = std::vector<const char*>(app_args.begin(), app_args.end());
    app_argv.push_back(nullptr);
    std::println(stderr, "Executing application: {}", app_argv.front());
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-const-cast)
    execvp(app_argv.front(), const_cast<char* const*>(app_argv.data()));

    // If execvp returns, it means there was an error
    // NOLINTNEXTLINE(concurrency-mt-unsafe)
    std::println(stderr, "Application failed: {}", std::strerror(errno));
    return EXIT_FAILURE;
  } catch (...) {
    grape::Exception::print();
    return EXIT_FAILURE;
  }
}
