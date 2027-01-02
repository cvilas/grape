//=================================================================================================
// Copyright (C) 2027 GRAPE Contributors
//=================================================================================================

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>

#include <catch2/catch_test_macros.hpp>

#include "grape/linalg/frames.h"
#include "grape/linalg/matrix.h"
#include "grape/linalg/quaternion.h"
#include "grape/linalg/serdes.h"
#include "grape/serdes/serdes.h"
#include "grape/serdes/stream.h"

namespace {

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

namespace linalg = grape::linalg;
namespace serdes = grape::serdes;

struct Map : linalg::Frame {};
struct Robot : linalg::Frame {};
struct Beacon : linalg::PointTag {};

using OutStream = serdes::OutStream<256>;

//-------------------------------------------------------------------------------------------------
/// @return The value after encoding and decoding, which must take the given number of bytes
template <typename T>
auto roundTrip(const T& value, std::size_t encoded_size) -> T {
  auto out = OutStream{};
  CHECK(serdes::Serialiser(out).pack(value));
  CHECK(out.size() == encoded_size);
  auto in = serdes::InStream(out.data());
  auto decoded = T{};
  CHECK(serdes::Deserialiser(in).unpack(decoded));
  CHECK(in.remaining() == 0);
  return decoded;
}

//-------------------------------------------------------------------------------------------------
template <typename Scalar>
auto isClose(const linalg::Matrix<3, 3, Scalar>& lhs, const linalg::Matrix<3, 3, Scalar>& rhs)
    -> bool {
  const auto difference = lhs - rhs;
  return std::ranges::all_of(difference.elements(), [](Scalar err) {
    return std::fabs(err) < Scalar{ 10 } * std::numeric_limits<Scalar>::epsilon();
  });
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Matrices and vectors are serialised exactly", "[linalg][serdes]") {
  const auto mat = linalg::Matrix<2, 3, float>{ 1.F, 2.F, 3.F, 4.F, 5.F, 6.F };
  CHECK(roundTrip(mat, 24) == mat);
  const auto vec = linalg::Vector3<Robot>{ 0.1, -2., 3. };
  CHECK(roundTrip(vec, 24).coordinates() == vec.coordinates());
  const auto disp = linalg::Displacement<Map, Map, Robot, float>{ 1.F, 2.F, 3.F };
  CHECK(roundTrip(disp, 12).coordinates() == disp.coordinates());
  const auto pos = linalg::Position<Map, Beacon>{ 1., 2., 3. };
  CHECK(roundTrip(pos, 24).coordinates() == pos.coordinates());
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Rotations and transforms are serialised to rounding error", "[linalg][serdes]") {
  // Up to half a turn, where quaternion extraction switches between its branches
  for (const auto angle : { 0., 0.3, -2., std::numbers::pi }) {
    using Rotation = linalg::Rotation<Map, Robot>;
    for (const auto& rot :
         { Rotation::aboutX(angle), Rotation::aboutY(angle), Rotation::aboutZ(angle) }) {
      CHECK(isClose(roundTrip(rot, 32).matrix(), rot.matrix()));
      const auto tf =
          linalg::Transform<Map, Robot>{ rot, linalg::Displacement<Map, Map, Robot>{ 1., 2., 3. } };
      const auto decoded = roundTrip(tf, 56);
      CHECK(isClose(decoded.rotation().matrix(), rot.matrix()));
      CHECK(decoded.translation().coordinates() == tf.translation().coordinates());
    }
  }
  const auto rot = linalg::Rotation<Map, Robot, float>::aboutZ(0.3F);
  CHECK(isClose(roundTrip(rot, 16).matrix(), rot.matrix()));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Data that is not a rotation is refused", "[linalg][serdes]") {
  static constexpr auto NOT_A_NUMBER = std::numeric_limits<double>::quiet_NaN();
  using Quaternion = linalg::Quaterniond;
  const auto invalid = std::array{
    Quaternion{ .x = 0., .y = 0., .z = 0., .w = 0. },
    Quaternion{ .x = 1., .y = 0., .z = 0., .w = 1. },
    Quaternion{ .x = 0., .y = NOT_A_NUMBER, .z = 0., .w = 1. },
  };
  for (const auto& quat : invalid) {
    auto out = OutStream{};
    CHECK(serdes::Serialiser(out).pack(quat));
    auto in = serdes::InStream(out.data());
    auto rot = linalg::Rotation<Map, Robot>{};
    CHECK(!serdes::Deserialiser(in).unpack(rot));
  }
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
