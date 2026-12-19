//=================================================================================================
// Copyright (C) 2025 GRAPE Contributors
//=================================================================================================

#include <algorithm>
#include <atomic>
#include <climits>
#include <cstdint>
#include <format>
#include <random>
#include <semaphore>
#include <string_view>
#include <thread>
#include <vector>

#include "catch2/catch_test_macros.hpp"
#include "grape/ipc/config.h"
#include "grape/ipc/raw_publisher.h"
#include "grape/ipc/raw_subscriber.h"
#include "grape/ipc/session.h"

namespace {

// NOLINTBEGIN(cert-err58-cpp)

// Built once per scope (see CMakeLists.txt) as separate processes
#ifdef GRAPE_IPC_TEST_NETWORK_SCOPE
constexpr auto SCOPE = grape::ipc::Config::Scope::Network;
constexpr auto SCOPE_NAME = std::string_view{ "network" };
#else
constexpr auto SCOPE = grape::ipc::Config::Scope::Host;
constexpr auto SCOPE_NAME = std::string_view{ "host" };
#endif

//=================================================================================================
TEST_CASE("Basic pub-sub on large message works", "[ipc]") {
  grape::ipc::init(grape::ipc::Config{ .scope = SCOPE });

  std::random_device rd;

  // Scope prefix plus a random 64-bit suffix makes the topic unique to this run, so concurrent
  // instances of this test (other scope, parallel ctest jobs, other hosts) cannot cross-talk
  const auto run_id = (static_cast<std::uint64_t>(rd()) << 32U) | rd();
  const auto topic = grape::ipc::Topic{
    .name = std::format("{}_pub_sub_test_{:016x}", SCOPE_NAME, run_id),
    .type_name = "byte",
  };

  // Create a large payload (eg: 1080p RGB image)
  constexpr auto PAYLOAD_SIZE = 1920U * 1080U * 3;
  auto payload = std::vector<std::byte>(PAYLOAD_SIZE);

  // Set random pattern in the payload
  std::mt19937 gen(rd());
  std::uniform_int_distribution<> dis(CHAR_MIN, CHAR_MAX);
  std::ranges::generate(payload,
                        [&gen, &dis] -> std::byte { return static_cast<std::byte>(dis(gen)); });

  // define subscriber callback
  std::binary_semaphore is_data_received{ 0 };
  auto received_msg = std::vector<std::byte>{};
  auto pub_id = 0UL;
  const auto recv_callback = [&is_data_received, &received_msg,
                              &pub_id](const grape::ipc::Sample& sample) -> void {
    received_msg = std::vector<std::byte>(sample.data.begin(), sample.data.end());
    pub_id = sample.info.publisher.id;
    is_data_received.release();
  };

  const auto qos = grape::ipc::QoS::BestEffort;

  // create pub/sub
  auto matched_sub_id = std::atomic_uint64_t{ 0 };
  const auto pub_match_cb = [&matched_sub_id](const grape::ipc::Match& match) -> void {
    matched_sub_id = match.remote_entity.id;
  };
  const auto publisher = grape::ipc::RawPublisher(topic, pub_match_cb);

  auto matched_pub_id = std::atomic_uint64_t{ 0 };
  const auto sub_match_cb = [&matched_pub_id](const grape::ipc::Match& match) -> void {
    matched_pub_id = match.remote_entity.id;
  };
  const auto subscriber = grape::ipc::RawSubscriber(topic, qos, recv_callback, sub_match_cb);

  // Wait for pub/sub registration
  constexpr auto RETRY_COUNT = 10U;
  auto count_down = RETRY_COUNT;
  while ((subscriber.publisherCount() == 0) && (count_down > 0)) {
    constexpr auto REG_WAIT_TIME = std::chrono::milliseconds(200);
    std::this_thread::sleep_for(REG_WAIT_TIME);
    count_down--;
  }
  REQUIRE(subscriber.publisherCount() == 1);
  REQUIRE(matched_sub_id != 0UL);
  REQUIRE(matched_pub_id != 0UL);
  REQUIRE(matched_sub_id == subscriber.id());
  REQUIRE(matched_pub_id == publisher.id());

  // publish payload
  const auto pub_result = publisher.publish({ payload.data(), payload.size() });
  REQUIRE(pub_result.has_value());

  // wait a reasonable time for subscriber to receive message
  constexpr auto RECV_WAIT_TIME = std::chrono::milliseconds(1000);
  const auto success = is_data_received.try_acquire_for(RECV_WAIT_TIME);
  REQUIRE(success);

  // verify message
  REQUIRE(received_msg.size() == PAYLOAD_SIZE);
  REQUIRE(received_msg == payload);
  REQUIRE(pub_id == publisher.id());
}

// NOLINTEND(cert-err58-cpp)

}  // namespace
