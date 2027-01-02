//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <chrono>
#include <format>
#include <string>

#include "catch2/catch_test_macros.hpp"
#include "catch2/matchers/catch_matchers_floating_point.hpp"
#include "grape/nav_interface/rings.h"

namespace {

namespace nav_interface = grape::nav_interface;
namespace rings = grape::nav_interface::rings;
using Status = grape::spmcq::Reader::Status;

// NOLINTBEGIN(bugprone-unchecked-optional-access)

//-------------------------------------------------------------------------------------------------
/// Rings are system-wide: tests must not collide with a running node, or with each other
auto uniqueName() -> std::string {
  return std::format("nav_rings_test_{}",
                     std::chrono::system_clock::now().time_since_epoch().count());
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Frames cross a ring intact and in order", "[nav_interface][rings]") {
  const auto name = uniqueName();
  auto writer = rings::createWriter<nav_interface::BaroSample>(name);
  REQUIRE(writer.has_value());
  auto reader = rings::connectReader<nav_interface::BaroSample>(name);
  REQUIRE(reader.has_value());

  CHECK(rings::read<nav_interface::BaroSample>(*reader).error() == Status::Empty);
  const auto time = nav_interface::Timestamp{ std::chrono::seconds{ 3 } };
  for (const auto altitude : { 10., 11. }) {
    rings::write(*writer, nav_interface::BaroSample{ .time = time, .altitude = altitude });
  }
  for (const auto altitude : { 10., 11. }) {
    const auto frame = rings::read<nav_interface::BaroSample>(*reader);
    REQUIRE(frame.has_value());
    CHECK(frame->time == time);
    CHECK_THAT(frame->altitude, Catch::Matchers::WithinULP(altitude, 0));
  }
  CHECK(rings::read<nav_interface::BaroSample>(*reader).error() == Status::Empty);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A reader lapped by the writer reports lost frames", "[nav_interface][rings]") {
  const auto name = uniqueName();
  auto writer = rings::createWriter<nav_interface::BaroSample>(name);
  REQUIRE(writer.has_value());
  auto reader = rings::connectReader<nav_interface::BaroSample>(name);
  REQUIRE(reader.has_value());

  for (auto idx = 0UZ; idx <= rings::Ring<nav_interface::BaroSample>::FRAMES; ++idx) {
    rings::write(*writer, nav_interface::BaroSample{});
  }
  CHECK(rings::read<nav_interface::BaroSample>(*reader).error() == Status::Dropped);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A reader of another frame type is refused", "[nav_interface][rings]") {
  const auto name = uniqueName();
  const auto writer = rings::createWriter<nav_interface::BaroSample>(name);
  REQUIRE(writer.has_value());
  CHECK_FALSE(rings::connectReader<nav_interface::MagSample>(name).has_value());
  CHECK_FALSE(rings::createWriter<nav_interface::BaroSample>(name).has_value());  // one writer per
                                                                                  // ring
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A ring with the right tag but shorter frames is refused", "[nav_interface][rings]") {
  // read() copies sizeof(T) bytes per frame: from shorter frames, it would read across frames
  const auto name = uniqueName();
  const auto tag = rings::formatTag<nav_interface::BaroSample>();
  const auto writer = grape::spmcq::Writer::create(
      name, { .frame_length = sizeof(nav_interface::BaroSample) - 1, .num_frames = 4 },
      std::as_bytes(std::span{ tag }));
  REQUIRE(writer.has_value());
  CHECK_FALSE(rings::connectReader<nav_interface::BaroSample>(name).has_value());
}

// NOLINTEND(bugprone-unchecked-optional-access)

}  // namespace
