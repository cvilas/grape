//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <chrono>
#include <format>
#include <string>
#include <tuple>

#include "catch2/catch_test_macros.hpp"
#include "catch2/matchers/catch_matchers_floating_point.hpp"
#include "grape/ekf/rings.h"

namespace {

namespace ekf = grape::ekf;
namespace rings = grape::ekf::rings;
using Status = grape::spmcq::Reader::Status;

// NOLINTBEGIN(bugprone-unchecked-optional-access)

//-------------------------------------------------------------------------------------------------
/// Rings are system-wide: tests must not collide with a running node, or with each other
auto uniqueName() -> std::string {
  return std::format("ekf_rings_test_{}",
                     std::chrono::system_clock::now().time_since_epoch().count());
}

//-------------------------------------------------------------------------------------------------
/// A unique ring name. Rings outlive their writers, so the ring is removed when this goes out of
/// scope, even if a check fails; declare it before the writer.
struct TestRing {
  std::string name = uniqueName();
  TestRing() = default;
  ~TestRing() {
    std::ignore = grape::spmcq::Writer::remove(name);
  }
  TestRing(const TestRing&) = delete;
  TestRing(TestRing&&) = delete;
  auto operator=(const TestRing&) -> TestRing& = delete;
  auto operator=(TestRing&&) -> TestRing& = delete;
};

//-------------------------------------------------------------------------------------------------
TEST_CASE("Frames cross a ring intact and in order", "[ekf][rings]") {
  const auto ring = TestRing{};
  const auto& name = ring.name;
  auto writer = rings::createWriter<ekf::BaroSample>(name);
  REQUIRE(writer.has_value());
  auto reader = rings::connectReader<ekf::BaroSample>(name);
  REQUIRE(reader.has_value());

  CHECK(rings::read<ekf::BaroSample>(*reader).error() == Status::Empty);
  const auto time = ekf::Timestamp{ std::chrono::seconds{ 3 } };
  for (const auto altitude : { 10., 11. }) {
    rings::write(*writer, ekf::BaroSample{ .time = time, .altitude = altitude });
  }
  for (const auto altitude : { 10., 11. }) {
    const auto frame = rings::read<ekf::BaroSample>(*reader);
    REQUIRE(frame.has_value());
    CHECK(frame->time == time);
    CHECK_THAT(frame->altitude, Catch::Matchers::WithinULP(altitude, 0));
  }
  CHECK(rings::read<ekf::BaroSample>(*reader).error() == Status::Empty);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A reader lapped by the writer reports lost frames", "[ekf][rings]") {
  const auto ring = TestRing{};
  const auto& name = ring.name;
  auto writer = rings::createWriter<ekf::BaroSample>(name);
  REQUIRE(writer.has_value());
  auto reader = rings::connectReader<ekf::BaroSample>(name);
  REQUIRE(reader.has_value());

  for (auto idx = 0UZ; idx <= rings::Ring<ekf::BaroSample>::FRAMES; ++idx) {
    rings::write(*writer, ekf::BaroSample{});
  }
  CHECK(rings::read<ekf::BaroSample>(*reader).error() == Status::Dropped);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A reader of another frame type is refused", "[ekf][rings]") {
  const auto ring = TestRing{};
  const auto& name = ring.name;
  const auto writer = rings::createWriter<ekf::BaroSample>(name);
  REQUIRE(writer.has_value());
  CHECK_FALSE(rings::connectReader<ekf::MagSample>(name).has_value());
  CHECK_FALSE(rings::createWriter<ekf::BaroSample>(name).has_value());  // one writer per ring
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A ring with the right tag but shorter frames is refused", "[ekf][rings]") {
  // read() copies sizeof(T) bytes per frame: from shorter frames, it would read across frames
  const auto ring = TestRing{};
  const auto tag = rings::formatTag<ekf::BaroSample>();
  const auto writer = grape::spmcq::Writer::create(
      ring.name, { .frame_length = sizeof(ekf::BaroSample) - 1, .num_frames = 4 },
      std::as_bytes(std::span{ tag }));
  REQUIRE(writer.has_value());
  CHECK_FALSE(rings::connectReader<ekf::BaroSample>(ring.name).has_value());
}

// NOLINTEND(bugprone-unchecked-optional-access)

}  // namespace
