//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <random>
#include <semaphore>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include "catch2/catch_test_macros.hpp"
#include "grape/ipc/config.h"
#include "grape/ipc/discovery.h"
#include "grape/ipc/publisher.h"
#include "grape/ipc/session.h"
#include "grape/ipc/subscriber.h"

namespace {

using namespace std::chrono_literals;
namespace ipc = grape::ipc;

// Built once per scope (see CMakeLists.txt), as a process can only have one session
#ifdef GRAPE_IPC_TEST_NETWORK_SCOPE
constexpr auto SCOPE = ipc::Config::Scope::Network;
#else
constexpr auto SCOPE = ipc::Config::Scope::Host;
#endif

constexpr auto TIMEOUT = 5s;

//-------------------------------------------------------------------------------------------------
/// Starts the session on first use
/// @return Topic name that other processes and hosts running this test do not use
auto uniqueTopicName() -> std::string {
  static const auto session_id = [] {
    REQUIRE(not ipc::ok());
    REQUIRE_THROWS(ipc::RawPublisher(ipc::Topic{}));
    ipc::init({ .scope = SCOPE });
    REQUIRE(ipc::ok());
    REQUIRE_THROWS(ipc::init({}));
    return std::random_device{}();
  }();
  static auto count = 0;
  return std::format("ipc_test_{:08x}_{}", session_id, ++count);
}

//-------------------------------------------------------------------------------------------------
void waitForMatch(const auto& publisher, const auto& subscriber) {
  const auto deadline = std::chrono::steady_clock::now() + TIMEOUT;
  while (publisher.subscriberCount() == 0 || subscriber.publisherCount() == 0) {
    REQUIRE(std::chrono::steady_clock::now() < deadline);
    std::this_thread::sleep_for(1ms);
  }
}

//-------------------------------------------------------------------------------------------------
struct Message {
  std::uint64_t id{};
  std::string text;
};

struct MessageTopic {
  using DataType = Message;
  static constexpr auto QOS = ipc::QoS::BestEffort;
  static constexpr auto SERDES_BUFFER_SIZE = 64U;
  std::string name = uniqueTopicName();
  [[nodiscard]] auto topicName() const -> std::string {
    return name;
  }
};

using MessagePublisher = ipc::Publisher<MessageTopic>;
static_assert(std::is_nothrow_move_constructible_v<MessagePublisher>);
static_assert(not std::is_copy_constructible_v<MessagePublisher>);

//=================================================================================================
TEST_CASE("Raw endpoints match and exchange a large message", "[ipc]") {
  const auto topic = ipc::Topic{ .name = uniqueTopicName(), .type_name = "image" };
  auto matched_sub = std::atomic_uint64_t{ 0 };
  auto matched_pub = std::atomic_uint64_t{ 0 };
  auto received = std::vector<std::byte>{};
  auto info = ipc::SampleInfo{};
  auto is_received = std::binary_semaphore{ 0 };

  const auto publisher = ipc::RawPublisher(
      topic, [&](const ipc::Match& match) { matched_sub = match.remote_entity.id; });
  const auto subscriber = ipc::RawSubscriber(
      topic, ipc::QoS::BestEffort,
      [&](const ipc::Sample& sample) {
        received.assign(sample.data.begin(), sample.data.end());
        info = sample.info;
        is_received.release();
      },
      [&](const ipc::Match& match) { matched_pub = match.remote_entity.id; });
  waitForMatch(publisher, subscriber);

  constexpr auto IMAGE_SIZE = 1920U * 1080U * 3U;
  auto image = std::vector<std::byte>(IMAGE_SIZE);
  std::ranges::generate(image, [gen = std::minstd_rand{ std::random_device{}() }] mutable {
    return std::byte(gen());
  });
  REQUIRE(publisher.publish(image));
  REQUIRE(is_received.try_acquire_for(TIMEOUT));

  REQUIRE(received == image);
  REQUIRE(info.publisher.id == publisher.id());
  REQUIRE(info.type_name == topic.type_name);
  REQUIRE(matched_sub == subscriber.id());
  REQUIRE(matched_pub == publisher.id());

  const auto endpoints = ipc::discover().at(topic.name);
  REQUIRE(endpoints.publishers.at(0).entity_id.id == publisher.id());
  REQUIRE(endpoints.subscribers.at(0).entity_id.id == subscriber.id());
}

//=================================================================================================
TEST_CASE("Typed endpoints exchange data and report errors", "[ipc]") {
  const auto topic = MessageTopic{};
  auto received = std::array<std::expected<Message, ipc::Error>, 2>{};
  auto is_received = std::binary_semaphore{ 0 };

  auto original = ipc::Publisher(topic);
  const auto publisher = std::move(original);
  const auto subscriber =
      ipc::Subscriber(topic, [&, count = 0U](const auto& data, const auto& /*info*/) mutable {
        received.at(count++) = data;
        is_received.release();
      });
  waitForMatch(publisher, subscriber);

  REQUIRE(publisher.publish({ .id = 42, .text = "hello" }));
  REQUIRE(is_received.try_acquire_for(TIMEOUT));
  REQUIRE(received.at(0));
  REQUIRE(received.at(0)->id == 42);
  REQUIRE(received.at(0)->text == "hello");

  const auto too_large = Message{ .text = std::string(MessageTopic::SERDES_BUFFER_SIZE, 'x') };
  REQUIRE(publisher.publish(too_large) == std::unexpected{ ipc::Error::SerialisationFailed });

  const ipc::RawPublisher& raw_publisher = publisher;
  REQUIRE(raw_publisher.publish(std::vector<std::byte>(1)));
  REQUIRE(is_received.try_acquire_for(TIMEOUT));
  REQUIRE(received.at(1) == std::unexpected{ ipc::Error::DeserialisationFailed });
}

//=================================================================================================
TEST_CASE("Callbacks have completed once a subscriber is destroyed", "[ipc]") {
  static constexpr auto CALLBACK_DURATION = 100ms;
  const auto topic = ipc::Topic{ .name = uniqueTopicName() };
  auto is_started = std::binary_semaphore{ 0 };
  auto is_completed = std::atomic_bool{ false };
  const auto publisher = ipc::RawPublisher(topic);
  {
    const auto subscriber =
        ipc::RawSubscriber(topic, ipc::QoS::BestEffort, [&](const ipc::Sample& /*sample*/) {
          is_started.release();
          std::this_thread::sleep_for(CALLBACK_DURATION);
          is_completed = true;
        });
    waitForMatch(publisher, subscriber);
    REQUIRE(publisher.publish({}));
    REQUIRE(is_started.try_acquire_for(TIMEOUT));
  }
  REQUIRE(is_completed);
}

}  // namespace
