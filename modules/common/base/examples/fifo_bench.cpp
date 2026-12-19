//=================================================================================================
// Copyright (C) 2018 GRAPE Contributors
//=================================================================================================

// Throughput of FIFOBuffer at each end, with the writer and the reader on different threads. The
// thread at the other end runs as fast as it can, so the end being timed is the bottleneck.

#include <cstring>
#include <stop_token>
#include <thread>
#include <tuple>
#include <vector>

#include <benchmark/benchmark.h>

#include "grape/fifo_buffer.h"

namespace {

constexpr auto NUM_FRAMES = 256U;

//-------------------------------------------------------------------------------------------------
void setThroughput(benchmark::State& state, std::size_t frame_length) {
  state.SetItemsProcessed(state.iterations());
  state.SetBytesProcessed(state.iterations() * static_cast<std::int64_t>(frame_length));
}

//-------------------------------------------------------------------------------------------------
// Frames written per second, with a reader draining the buffer on another thread
void bmFifoWrite(benchmark::State& state) {
  const auto frame_length = static_cast<std::size_t>(state.range(0));
  auto fifo = grape::FIFOBuffer({ .frame_length = frame_length, .num_frames = NUM_FRAMES });
  const auto reader = std::jthread([&fifo](const std::stop_token& stop) -> void {
    while (not stop.stop_requested()) {
      std::ignore = fifo.visitToRead([](std::span<const std::byte> /*frame*/) -> void {});
    }
  });

  const auto data = std::vector<std::byte>(frame_length);
  const auto writer = [&data](std::span<std::byte> frame) -> void {
    std::memcpy(frame.data(), data.data(), data.size());
  };
  for (const auto st : state) {
    (void)st;
    while (not fifo.visitToWrite(writer)) {
    }
  }
  setThroughput(state, frame_length);
}

//-------------------------------------------------------------------------------------------------
// Frames read per second, with a writer filling the buffer on another thread
void bmFifoRead(benchmark::State& state) {
  const auto frame_length = static_cast<std::size_t>(state.range(0));
  auto fifo = grape::FIFOBuffer({ .frame_length = frame_length, .num_frames = NUM_FRAMES });
  const auto writer = std::jthread([&fifo](const std::stop_token& stop) -> void {
    while (not stop.stop_requested()) {
      std::ignore = fifo.visitToWrite([](std::span<std::byte> /*frame*/) -> void {});
    }
  });

  auto data = std::vector<std::byte>(frame_length);
  const auto reader = [&data](std::span<const std::byte> frame) -> void {
    std::memcpy(data.data(), frame.data(), frame.size_bytes());
  };
  for (const auto st : state) {
    (void)st;
    while (not fifo.visitToRead(reader)) {
    }
    benchmark::DoNotOptimize(data.data());
  }
  setThroughput(state, frame_length);
}

constexpr auto FRAME_LENGTH_MULT = 4;
constexpr auto FRAME_LENGTH_MIN = 8;
constexpr auto FRAME_LENGTH_MAX = 2048;

BENCHMARK(bmFifoWrite)
    ->RangeMultiplier(FRAME_LENGTH_MULT)
    ->Range(FRAME_LENGTH_MIN, FRAME_LENGTH_MAX)
    ->UseRealTime();

BENCHMARK(bmFifoRead)
    ->RangeMultiplier(FRAME_LENGTH_MULT)
    ->Range(FRAME_LENGTH_MIN, FRAME_LENGTH_MAX)
    ->UseRealTime();

}  // namespace

BENCHMARK_MAIN();
