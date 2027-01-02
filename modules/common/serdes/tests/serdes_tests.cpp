//=================================================================================================
// Copyright (C) 2024 GRAPE Contributors
//=================================================================================================

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "catch2/catch_test_macros.hpp"
#include "grape/serdes/serdes.h"
#include "grape/serdes/stream.h"

namespace {

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

/// A class with an invariant, which its codec checks
class Even {
public:
  constexpr Even() = default;
  static constexpr auto from(std::int32_t value) -> std::optional<Even> {
    auto even = Even{};
    even.value_ = value;
    return (value % 2 == 0) ? std::optional{ even } : std::nullopt;
  }
  [[nodiscard]] constexpr auto value() const -> std::int32_t {
    return value_;
  }
  auto operator==(const Even&) const -> bool = default;

private:
  std::int32_t value_{ 0 };
};

}  // namespace

template <>
struct grape::serdes::Codec<Even> {
  static constexpr auto encode(const Even& even) -> std::int32_t {
    return even.value();
  }
  static constexpr auto decode(std::int32_t value) -> std::optional<Even> {
    return Even::from(value);
  }
};

namespace {

using grape::serdes::Deserialiser;
using grape::serdes::InStream;
using grape::serdes::Serialiser;
using OutStream = grape::serdes::OutStream<256>;

enum class Mode : std::uint8_t { Idle, Active };

struct Point {
  std::int32_t x{};
  std::int16_t y{};
  auto operator==(const Point&) const -> bool = default;
};

// Has no padding, unlike Point
struct Pair {
  std::uint16_t first{};
  std::array<std::uint8_t, 2> second{};
  auto operator==(const Pair&) const -> bool = default;
};
struct References {
  // NOLINTBEGIN(cppcoreguidelines-avoid-const-or-ref-data-members)
  const double& first;
  const double& second;
  // NOLINTEND(cppcoreguidelines-avoid-const-or-ref-data-members)
};
using grape::serdes::detail::IS_BLOCK;
static_assert(IS_BLOCK<Pair> and not IS_BLOCK<Point> and not IS_BLOCK<References>);

struct Message {
  std::string name;
  Mode mode{};
  bool flag{};
  std::vector<Point> points;
  std::variant<std::int32_t, Point, std::string> variant;
  auto operator==(const Message&) const -> bool = default;
};

// @return true if the value is encoded in the specified number of bytes and decodes to itself, and
// decoding fails if any of those bytes are missing
template <typename T>
constexpr auto roundTrips(const T& value, std::size_t encoded_size) -> bool {
  auto out = OutStream{};
  auto ser = Serialiser(out);
  if (not ser.pack(value) or out.size() != encoded_size) {
    return false;
  }
  for (auto size = 0UZ; size < encoded_size; ++size) {
    auto truncated = InStream(out.data().first(size));
    auto des = Deserialiser(truncated);
    auto decoded = T{};
    if (des.unpack(decoded)) {
      return false;
    }
  }
  auto in = InStream(out.data());
  auto des = Deserialiser(in);
  auto decoded = T{};
  return des.unpack(decoded) and std::ranges::equal_to{}(decoded, value) and in.remaining() == 0;
}

constexpr auto scalarsRoundTrip() -> bool {
  return roundTrips(std::int8_t{ -42 }, 1) and roundTrips(std::uint16_t{ 1000 }, 2) and
         roundTrips(std::int32_t{ -123456 }, 4) and roundTrips(std::uint64_t{ 9876543210 }, 8) and
         roundTrips(3.14F, 4) and roundTrips(-0.1, 8) and  //
         roundTrips(true, 1) and roundTrips(false, 1) and roundTrips(Mode::Active, 1);
}

constexpr auto chronoRoundTrips() -> bool {
  using std::chrono::nanoseconds;
  using TimePoint = std::chrono::time_point<std::chrono::system_clock, nanoseconds>;
  return roundTrips(nanoseconds{ -5 }, 8) and roundTrips(TimePoint{ nanoseconds{ 123456789 } }, 8);
}

constexpr auto containersRoundTrip() -> bool {
  return roundTrips(std::string{}, 8) and roundTrips(std::string{ "Hello" }, 8 + 5) and
         roundTrips(std::vector<double>{ 1.1, 2.2 }, 8 + 16) and
         roundTrips(std::vector<std::byte>{ std::byte{ 7 } }, 8 + 1) and
         roundTrips(std::vector<std::string>{ "a", "bc" }, 8 + (8 + 1) + (8 + 2)) and
         roundTrips(std::vector<Pair>{ { .first = 1, .second = { 2, 3 } }, {} }, 8 + 8) and
         roundTrips(std::array<bool, 3>{ true, false, true }, 3) and
         roundTrips(std::array<Point, 2>{ { { .x = 1, .y = 2 }, { .x = 3, .y = 4 } } }, 12);
}

constexpr auto codecsRoundTrip() -> bool {
  struct Numbers {
    Even even;
    std::uint8_t other{};
    auto operator==(const Numbers&) const -> bool = default;
  };
  const auto even = Even::from(6).value_or(Even{});
  return roundTrips(even, 4) and roundTrips(std::vector<Even>{ even, {} }, 8 + 8) and
         roundTrips(Numbers{ .even = even, .other = 1 }, 4 + 1);
}

constexpr auto compositesRoundTrip() -> bool {
  return roundTrips(
      Message{
          .name = "robot",
          .mode = Mode::Active,
          .flag = true,
          .points = { { .x = 1, .y = 2 }, { .x = 3, .y = 4 } },
          .variant = Point{ .x = 5, .y = 6 },
      },
      (8 + 5) + 1 + 1 + (8 + 12) + (8 + 6));
}

// Decoders in other languages depend on this format
constexpr auto matchesWireFormat() -> bool {
  struct Data {
    std::uint16_t number;
    bool flag;
    Pair pair;
    std::string text;
  };
  constexpr auto EXPECTED = std::to_array<std::uint8_t>(
      { 0x34, 0x12, 1, 0x78, 0x56, 3, 4, 2, 0, 0, 0, 0, 0, 0, 0, 'h', 'i' });
  auto out = OutStream{};
  auto ser = Serialiser(out);
  return ser.pack(Data{
             .number = 0x1234,
             .flag = true,
             .pair = { .first = 0x5678, .second = { 3, 4 } },
             .text = "hi",
         }) and
         std::ranges::equal(out.data(), EXPECTED, {}, std::to_integer<std::uint8_t>);
}

// @return true if decoding `encoded` as type T fails
template <typename T, typename U>
constexpr auto rejects(const U& encoded) -> bool {
  auto out = OutStream{};
  auto ser = Serialiser(out);
  const auto is_packed = ser.pack(encoded);
  auto in = InStream(out.data());
  auto des = Deserialiser(in);
  auto decoded = T{};
  return is_packed and not des.unpack(decoded);
}

constexpr auto rejectsCorruptData() -> bool {
  constexpr auto HUGE_SIZE = std::numeric_limits<std::size_t>::max();
  constexpr auto LARGE_SIZE = std::size_t{ 1 } << 40U;
  return rejects<bool>(std::uint8_t{ 2 }) and rejects<std::array<bool, 1>>(std::uint8_t{ 2 }) and
         rejects<std::string>(HUGE_SIZE) and rejects<std::string>(LARGE_SIZE) and
         rejects<std::vector<double>>(HUGE_SIZE) and rejects<std::vector<Point>>(LARGE_SIZE) and
         rejects<std::variant<std::int32_t, bool>>(std::size_t{ 2 }) and
         rejects<Even>(std::int32_t{ 3 });
}

constexpr auto rejectsValueThatDoesNotFit() -> bool {
  auto out = grape::serdes::OutStream<10>{};
  auto ser = Serialiser(out);
  return not ser.pack(std::string{ "abc" });
}

// Types that convert to std::string are not packed as one
template <typename T>
concept Packable = requires(Serialiser<OutStream> ser, const T& value) { ser.pack(value); };
static_assert(Packable<std::string> and not Packable<const char*> and not Packable<long double>);

// Types without padding are encoded field by field at compile time, and as a block at runtime: test
// both
constexpr auto allPass() -> bool {
  return scalarsRoundTrip() and chronoRoundTrips() and containersRoundTrip() and
         codecsRoundTrip() and compositesRoundTrip() and matchesWireFormat() and
         rejectsCorruptData() and rejectsValueThatDoesNotFit();
}
static_assert(allPass());

//-------------------------------------------------------------------------------------------------
TEST_CASE("Serialisation and deserialisation", "[serdes]") {
  CHECK(scalarsRoundTrip());
  CHECK(chronoRoundTrips());
  CHECK(containersRoundTrip());
  CHECK(compositesRoundTrip());
  CHECK(matchesWireFormat());
  CHECK(rejectsCorruptData());
  CHECK(rejectsValueThatDoesNotFit());
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
