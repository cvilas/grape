//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <cstring>
#include <span>
#include <vector>

#include <benchmark/benchmark.h>

#include "grape/realtime/spmcq.h"

namespace {

using grape::spmcq::Reader;
using grape::spmcq::Writer;

constexpr auto NAME = "spmcq_bench";

//-------------------------------------------------------------------------------------------------
void write(Writer& writer, const std::vector<std::byte>& data) {
  writer.visit([&data](std::span<std::byte> frame) -> bool {
    std::memcpy(frame.data(), data.data(), data.size());
    return true;
  });
}

//-------------------------------------------------------------------------------------------------
void bmSpmcqWrite(benchmark::State& state) {
  static constexpr auto NUM_FRAMES = 1024UZ;
  const auto data = std::vector<std::byte>(static_cast<std::size_t>(state.range(0)));
  auto writer =
      Writer::create(NAME, { .frame_length = data.size(), .num_frames = NUM_FRAMES }).value();
  for ([[maybe_unused]] const auto st : state) {
    write(writer, data);
    benchmark::ClobberMemory();
  }
}

//-------------------------------------------------------------------------------------------------
void bmSpmcqRead(benchmark::State& state) {
  auto data = std::vector<std::byte>(static_cast<std::size_t>(state.range(0)));
  const auto num_reads = static_cast<std::size_t>(state.max_iterations);
  // One frame more than is read, so that the reader is not lapped
  auto writer =
      Writer::create(NAME, { .frame_length = data.size(), .num_frames = num_reads + 1UZ }).value();
  auto reader = Reader::connect(NAME).value();
  for (auto i = 0UZ; i < num_reads; ++i) {
    write(writer, data);
  }

  for ([[maybe_unused]] const auto st : state) {
    const auto status = reader.visit([&data](std::span<const std::byte> frame) -> bool {
      std::memcpy(data.data(), frame.data(), frame.size_bytes());
      return true;
    });
    if (status != Reader::Status::Ok) {
      state.SkipWithError("read failed");
      break;
    }
    benchmark::ClobberMemory();
  }
}

constexpr auto MAX_ITERATIONS = 1000000U;
constexpr auto DATA_SIZE_MULT = 2U;
constexpr auto DATA_SIZE_MIN = 8;
constexpr auto DATA_SIZE_MAX = 2048;

BENCHMARK(bmSpmcqWrite)
    ->RangeMultiplier(DATA_SIZE_MULT)
    ->Range(DATA_SIZE_MIN, DATA_SIZE_MAX)
    ->Iterations(MAX_ITERATIONS);

BENCHMARK(bmSpmcqRead)
    ->RangeMultiplier(DATA_SIZE_MULT)
    ->Range(DATA_SIZE_MIN, DATA_SIZE_MAX)
    ->Iterations(MAX_ITERATIONS);

}  // namespace

BENCHMARK_MAIN();
