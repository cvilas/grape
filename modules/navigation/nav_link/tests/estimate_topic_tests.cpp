//=================================================================================================
// Copyright (C) 2027 GRAPE Contributors
//=================================================================================================

#include <chrono>
#include <cmath>

#include <catch2/catch_test_macros.hpp>

#include "estimate_topic.h"
#include "grape/ipc/topic.h"
#include "grape/nav_interface/types.h"
#include "grape/serdes/serdes.h"
#include "grape/serdes/stream.h"
#include "grape/wall_clock.h"

namespace {

namespace nav_link = grape::nav_link;
using grape::nav_interface::Estimate;
using grape::nav_interface::Timestamp;
using std::chrono::hours;
using std::chrono::milliseconds;

static_assert(grape::ipc::TopicAttributes<nav_link::EstimateTopic>);

//-------------------------------------------------------------------------------------------------
TEST_CASE("Estimates fit in a message and arrive as sent", "[nav_link]") {
  static constexpr auto TURN = 0.5;
  auto sent = Estimate{};
  sent.utc_time = grape::WallClock::now();
  sent.attitude = decltype(sent.attitude)::aboutZ(TURN);
  sent.position_std = decltype(sent.position_std){ 0., 0., 1. };  // the last member

  auto out = grape::serdes::OutStream<nav_link::EstimateTopic::SERDES_BUFFER_SIZE>{};
  CHECK(grape::serdes::Serialiser(out).pack(sent));
  auto in = grape::serdes::InStream(out.data());
  auto received = Estimate{};
  CHECK(grape::serdes::Deserialiser(in).unpack(received));
  CHECK(received.utc_time == sent.utc_time);
  CHECK(received.position_std.coordinates() == sent.position_std.coordinates());
  static constexpr auto TOLERANCE = 1e-12;
  CHECK(std::fabs(received.attitude.matrix()(0, 1) - sent.attitude.matrix()(0, 1)) < TOLERANCE);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("An estimate keeps its age on the local clock", "[nav_link]") {
  static constexpr auto AGE = milliseconds{ 30 };
  const auto utc_now = grape::WallClock::now();
  const auto now = Timestamp{ hours{ 2 } };
  CHECK(now - nav_link::toLocalTime(utc_now - AGE, utc_now, now) == AGE);
}

}  // namespace
