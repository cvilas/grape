//=================================================================================================
// Copyright (C) 2023 GRAPE Contributors
//=================================================================================================

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <optional>
#include <print>

#include "grape/compiler_attributes.h"
#include "grape/realtime/schedule.h"
#include "grape/realtime/thread.h"

namespace {

std::atomic_flag s_exit = false;  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

//-------------------------------------------------------------------------------------------------
// signal handler
void onSignal(int /*signum*/) {
  s_exit.test_and_set();
  s_exit.notify_one();
}

//-------------------------------------------------------------------------------------------------
// A statistics accumulator
class Profiler {
public:
  struct Stats {
    std::uint64_t num_samples{};
    double min{};
    double max{};
    double mean{};
    double variance{};
  };
  void addSample(double sample);
  [[nodiscard]] auto stats() const GRAPE_LIFETIMEBOUND -> const Stats&;

private:
  Stats stats_;
  double ssd_{ 0 };  //!< sum of square of differences
};

}  // namespace

//=================================================================================================
// Example program demonstrates the recommended approach to building a realtime application.
// - Delegates realtime execution path to a separate thread. (which just accumulates timing stats)
// - Main thread continues unprivileged and handles events, I/O, user inputs, etc.
auto main() -> int {
  std::ignore = signal(SIGINT, onSignal);
  std::ignore = signal(SIGTERM, onSignal);

  try {
    // disable swap
    const auto is_mem_locked = grape::realtime::lockMemory();
    if (not is_mem_locked) {
      std::println("Main thread: {}. Continuing ..", is_mem_locked.error().message());
    }

    // create task configurator
    auto rt_task = grape::realtime::Thread::Config();

    // set task thread identifier
    rt_task.name = "rt_task";

    // set task update interval
    static constexpr auto PROCESS_INTERVAL = std::chrono::microseconds(1000);
    rt_task.interval = PROCESS_INTERVAL;

    // Define CPU cores to allocate to non-rt and rt threads. These should be non-intersecting sets
    static constexpr auto CPUS_RT = { 2U };
    static constexpr auto CPUS_NON_RT = { 0U, 1U };

    // Set main thread CPU affinity here. Will assign rt thread CPU affinity in task setup().
    const auto is_main_cpu_set = grape::realtime::setCpuAffinity(CPUS_NON_RT);
    if (not is_main_cpu_set) {
      std::println("Main thread: {}. Continuing ..", is_main_cpu_set.error().message());
    } else {
      std::println("Main thread: Set to run on CPUs {}", CPUS_NON_RT);
    }

    // set task thread to run on a specific CPU with real-time scheduling policy
    rt_task.setup = [] -> bool {
      std::println("Setup started");
      const auto is_task_cpu_set = grape::realtime::setCpuAffinity(CPUS_RT);
      if (not is_task_cpu_set) {
        std::println("Task thread: {}. Continuing ..", is_task_cpu_set.error().message());
      } else {
        std::println("Task thread: Set to run on CPUs {}", CPUS_RT);
      }

      static constexpr auto RT_PRIORITY = 20;
      const auto is_scheduled = grape::realtime::setSchedule(
          { .policy = grape::realtime::Schedule::Policy::Realtime, .priority = RT_PRIORITY });
      if (not is_scheduled) {
        std::println("Task thread: {}. Continuing ..", is_scheduled.error().message());
      } else {
        std::println("Task thread: Scheduled to run at RT priority {}", RT_PRIORITY);
      }
      std::println("Setup done");
      return true;
    };

    Profiler profiler;
    std::optional<grape::realtime::Thread::ProcessClock::time_point> last_tp;

    // set the periodic process function for the task thread
    rt_task.process = [&profiler, &last_tp] -> bool {
      const auto tp = grape::realtime::Thread::ProcessClock::now();
      if (last_tp) {
        const auto dt = std::chrono::duration<double>(tp - *last_tp).count();
        profiler.addSample(dt);
      }
      last_tp = tp;
      return true;
    };

    // set the clean up function for the task thread
    rt_task.teardown = [] -> void { std::println("\nTeardown"); };

    // off we go. start the task
    auto task = grape::realtime::Thread(std::move(rt_task));
    task.start();

    // main thread continues to handle regular tasks such as event handling
    std::println("\nPress ctrl-c to exit");
    s_exit.wait(false);

    // Send request to exit thread
    task.stop();

    // print results from task before exit
    const auto& stats = profiler.stats();
    if (stats.num_samples == 0) {
      std::println("No complete process intervals recorded.");
    } else {
      std::println("Process intervals (seconds): min={:.9f}, max={:.9f}, mean={:.9f} ({} samples)",
                   stats.min, stats.max, stats.mean, stats.num_samples);
      if (stats.num_samples > 1) {
        std::println("Sample standard deviation: {:.9f} seconds", std::sqrt(stats.variance));
      } else {
        std::println("Sample standard deviation requires at least two intervals.");
      }
    }

  } catch (...) {
    grape::Exception::print();
    return EXIT_FAILURE;
  }
  return EXIT_SUCCESS;
}

//-------------------------------------------------------------------------------------------------
inline void Profiler::addSample(double sample) {
  // Numerically stable version of Welford's online algorithm from
  // https://en.wikipedia.org/wiki/Algorithms_for_calculating_variance
  if (stats_.num_samples == 0) {
    stats_.min = sample;
    stats_.max = sample;
  } else {
    stats_.min = std::min(sample, stats_.min);
    stats_.max = std::max(sample, stats_.max);
  }
  stats_.num_samples += 1;
  const auto delta = sample - stats_.mean;
  stats_.mean += delta / static_cast<double>(stats_.num_samples);
  const auto delta2 = sample - stats_.mean;
  ssd_ += delta * delta2;
  if (stats_.num_samples > 1) {
    stats_.variance = ssd_ / static_cast<double>(stats_.num_samples - 1);
  }
}

//-------------------------------------------------------------------------------------------------
inline auto Profiler::stats() const GRAPE_LIFETIMEBOUND -> const Profiler::Stats& {
  return stats_;
}
