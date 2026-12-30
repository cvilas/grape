//=================================================================================================
// Copyright (C) 2018 GRAPE Contributors
//=================================================================================================

#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <expected>
#include <initializer_list>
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
/// Utility to run any application with a user specified priority and CPU affinity
/// usage:
/// grape_run_rt --priority=<prio> --cpus=<list,of,cpus> -- <appln> <appln options>
///
auto main(int argc, char* argv[]) -> int {
  try {
    static constexpr auto DEFAULT_RT_PRIORITY = 20;
    static constexpr auto DEFAULT_CPUS = { 1U, 2U };
    const auto args =
        grape::conio::ProgramDescription("Application runner")
            .declareOption<int>("priority", "Application runtime priority", DEFAULT_RT_PRIORITY)
            .declareOption<std::vector<unsigned int>>("cpus", "CPU core to run on", DEFAULT_CPUS)
            .parse(argc, argv);
    const auto app_args = args.rest().subspan(1);  // after '--'
    if (app_args.empty()) {
      std::println("No application specified. Usage: {} [options] -- <app> <app options>",
                   args.rest().front());
      return EXIT_FAILURE;
    }
    const auto cpus = args.get<std::vector<unsigned int>>("cpus");
    const auto priority = static_cast<std::uint8_t>(args.get<int>("priority"));

    // Set CPU affinity
    const auto cpu_set_err = grape::realtime::setCpuAffinity(cpus);
    if (not cpu_set_err) {
      std::println("Could not set CPU affinity: {}", cpu_set_err.error().message());
      return EXIT_FAILURE;
    }
    std::println("Assigned CPU: {}", cpus);

    // set real-time schedule
    const auto is_scheduled = grape::realtime::setSchedule(
        { .policy = grape::realtime::Schedule::Policy::Realtime, .priority = priority });
    if (not is_scheduled) {
      std::println("Could not set RT schedule: {}", is_scheduled.error().message());
      return EXIT_FAILURE;
    }
    std::println("Assigned RT priority: {}", priority);

    // drop privileges
    if (setuid(getuid()) == -1) {
      std::println("Setuid failed: {}", std::strerror(errno));  // NOLINT(concurrency-mt-unsafe)
      return EXIT_FAILURE;
    }

    // run the application
    auto app_argv = std::vector<const char*>(app_args.begin(), app_args.end());
    app_argv.push_back(nullptr);
    std::println("Executing application: {}", app_argv.front());
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-const-cast)
    execvp(app_argv.front(), const_cast<char* const*>(app_argv.data()));

    // If execvp returns, it means there was an error
    std::println("Application failed: {}", std::strerror(errno));  // NOLINT(concurrency-mt-unsafe)
    return EXIT_FAILURE;
  } catch (...) {
    grape::Exception::print();
    return EXIT_FAILURE;
  }
}
