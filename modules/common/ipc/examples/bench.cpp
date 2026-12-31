//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <benchmark/benchmark.h>

#include "grape/ipc/config.h"
#include "grape/ipc/publisher.h"
#include "grape/ipc/session.h"
#include "grape/ipc/subscriber.h"

namespace {

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

//-------------------------------------------------------------------------------------------------
struct Pose {
  std::int64_t nanoseconds{};
  std::array<double, 3> position{};
  std::array<double, 4> orientation{};
};

struct PoseTopic {
  using DataType = Pose;
  static constexpr auto QOS = grape::ipc::QoS::BestEffort;
  static constexpr auto SERDES_BUFFER_SIZE = 1024U;
  static constexpr auto TOPIC = "ipc_bench_pose";
  static auto topicName() -> std::string {
    return TOPIC;
  }
};

//-------------------------------------------------------------------------------------------------
/// Publishes messages one at a time, waiting for each to arrive before sending the next
void roundTrip(benchmark::State& state, const auto& publisher, const auto& subscriber,
               const std::atomic_uint64_t& num_received, const auto& message) {
  while (publisher.subscriberCount() == 0 || subscriber.publisherCount() == 0) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  const auto publish = [&] {
    if (not publisher.publish(message)) {
      throw std::runtime_error("Publish failed");
    }
  };
  while (num_received == 0) {  // transport is set up on the first few messages
    publish();
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  for (const auto st : state) {
    const auto count = num_received.load();
    publish();
    num_received.wait(count);
  }
}

//-------------------------------------------------------------------------------------------------
void bmRaw(benchmark::State& state) {
  const auto message = std::vector<std::byte>(static_cast<std::size_t>(state.range(0)));
  const auto topic = grape::ipc::Topic{ .name = "ipc_bench_raw", .type_name = "bytes" };
  auto num_received = std::atomic_uint64_t{ 0 };
  const auto publisher = grape::ipc::RawPublisher(topic);
  const auto subscriber =
      grape::ipc::RawSubscriber(topic, grape::ipc::QoS::BestEffort, [&](const auto& /*sample*/) {
        ++num_received;
        num_received.notify_one();
      });
  roundTrip(state, publisher, subscriber, num_received, message);
  state.SetBytesProcessed(state.iterations() * state.range(0));
}

//-------------------------------------------------------------------------------------------------
void bmTyped(benchmark::State& state) {
  auto num_received = std::atomic_uint64_t{ 0 };
  const auto publisher = grape::ipc::Publisher(PoseTopic{});
  const auto subscriber =
      grape::ipc::Subscriber(PoseTopic{}, [&](const auto& /*data*/, const auto& /*info*/) {
        ++num_received;
        num_received.notify_one();
      });
  roundTrip(state, publisher, subscriber, num_received, Pose{});
}

//-------------------------------------------------------------------------------------------------
void bmNoSubscribers(benchmark::State& state) {
  const auto publisher = grape::ipc::Publisher(PoseTopic{});
  for (const auto st : state) {
    (void)st;
    benchmark::DoNotOptimize(publisher.publish(Pose{}));
  }
}

BENCHMARK(bmNoSubscribers);
// Fixed iterations, as each run of a benchmark waits for its endpoints to match
BENCHMARK(bmTyped)->Iterations(50'000)->UseRealTime();
BENCHMARK(bmRaw)->Arg(64)->Arg(65'536)->Iterations(50'000)->UseRealTime();
BENCHMARK(bmRaw)->Arg(1'048'576)->Arg(6'220'800)->Iterations(2'000)->UseRealTime();

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace

//=================================================================================================
auto main(int argc, char* argv[]) -> int {
  benchmark::Initialize(&argc, argv);
  grape::ipc::init(grape::ipc::Config{});
  benchmark::RunSpecifiedBenchmarks();
  return 0;
}
