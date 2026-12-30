//=================================================================================================
// Copyright (C) 2024 GRAPE Contributors
//=================================================================================================

#include <cstdint>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

#include <benchmark/benchmark.h>

#include "grape/serdes/serdes.h"
#include "grape/serdes/stream.h"

namespace {

//-------------------------------------------------------------------------------------------------
struct Position {
  double x{};
  double y{};
  double z{};
};

//-------------------------------------------------------------------------------------------------
struct Quaternion {
  double x{};
  double y{};
  double z{};
  double w{};
};

//-------------------------------------------------------------------------------------------------
struct PoseStamped {
  std::int64_t nanoseconds{};
  Position position{};
  Quaternion orientation{};
};

//-------------------------------------------------------------------------------------------------
struct Person {
  std::string name;
  std::int32_t id{};
  std::string email;
  std::vector<float> scores;
};

using Command = std::variant<std::int32_t, Position, Quaternion, PoseStamped>;

auto makePerson() -> Person {
  // NOLINTNEXTLINE(cppcoreguidelines-avoid-magic-numbers)
  return { .name = "John Doe", .id = 25, .email = "john.doe@example.com", .scores = { 1, 2, 3 } };
}

constexpr auto BUFFER_INIT_SIZE = 1024U;
using OutStream = grape::serdes::OutStream<BUFFER_INIT_SIZE>;
using grape::serdes::InStream;
using Serialiser = grape::serdes::Serialiser<OutStream>;
using Deserialiser = grape::serdes::Deserialiser<InStream>;

//-------------------------------------------------------------------------------------------------
void bmSerialize(benchmark::State& state, const auto& value) {
  auto buf = OutStream();
  auto serializer = Serialiser(buf);

  for (const auto st : state) {
    (void)st;
    buf.reset();
    if (not serializer.pack(value)) {
      throw std::runtime_error("Serialisation error");
    }

    benchmark::DoNotOptimize(buf);
    benchmark::ClobberMemory();
  }
}

//-------------------------------------------------------------------------------------------------
void bmDeserialize(benchmark::State& state, const auto& value) {
  auto obuf = OutStream();
  auto serializer = Serialiser(obuf);
  if (not serializer.pack(value)) {
    throw std::runtime_error("Serialisation error");
  }

  auto deserialized = std::remove_cvref_t<decltype(value)>{};
  for (const auto st : state) {
    (void)st;
    auto ibuf = InStream(obuf.data());
    auto deserializer = Deserialiser(ibuf);
    if (not deserializer.unpack(deserialized)) {
      throw std::runtime_error("Deserialisation error");
    }

    benchmark::DoNotOptimize(deserialized);
    benchmark::ClobberMemory();
  }
}

BENCHMARK_CAPTURE(bmSerialize, struct, PoseStamped{});
BENCHMARK_CAPTURE(bmDeserialize, struct, PoseStamped{});
BENCHMARK_CAPTURE(bmSerialize, strings_and_vector, makePerson());
BENCHMARK_CAPTURE(bmDeserialize, strings_and_vector, makePerson());
BENCHMARK_CAPTURE(bmSerialize, variant, Command{ PoseStamped{} });
BENCHMARK_CAPTURE(bmDeserialize, variant, Command{ PoseStamped{} });

}  // namespace

BENCHMARK_MAIN();
