//=================================================================================================
// Copyright (C) 2018 GRAPE Contributors
//=================================================================================================

// Throughput of FIFOBuffer at each end, with the writer and the reader on different threads. The
// thread at the other end runs as fast as it can, so the end being timed is the bottleneck. The
// other end either leaves the frame untouched (idle) or copies it, as a real peer would.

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
void bmFifoWrite(benchmark::State& state, bool reader_copies) {
  const auto frame_length = static_cast<std::size_t>(state.range(0));
  auto fifo = grape::FIFOBuffer({ .frame_length = frame_length, .num_frames = NUM_FRAMES });
  const auto reader =
      std::jthread([&fifo, frame_length, reader_copies](const std::stop_token& stop) {
        auto sink = std::vector<std::byte>(frame_length);
        const auto copy = [&sink](std::span<const std::byte> frame) -> void {
          std::memcpy(sink.data(), frame.data(), frame.size_bytes());
          benchmark::DoNotOptimize(sink.data());
        };
        const auto ignore = [](std::span<const std::byte> /*frame*/) -> void {};
        while (not stop.stop_requested()) {
          std::ignore = reader_copies ? fifo.visitToRead(copy) : fifo.visitToRead(ignore);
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
void bmFifoRead(benchmark::State& state, bool writer_copies) {
  const auto frame_length = static_cast<std::size_t>(state.range(0));
  auto fifo = grape::FIFOBuffer({ .frame_length = frame_length, .num_frames = NUM_FRAMES });
  const auto writer =
      std::jthread([&fifo, frame_length, writer_copies](const std::stop_token& stop) {
        const auto source = std::vector<std::byte>(frame_length);
        const auto copy = [&source](std::span<std::byte> frame) -> void {
          std::memcpy(frame.data(), source.data(), source.size());
        };
        const auto ignore = [](std::span<std::byte> /*frame*/) -> void {};
        while (not stop.stop_requested()) {
          std::ignore = writer_copies ? fifo.visitToWrite(copy) : fifo.visitToWrite(ignore);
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

BENCHMARK_CAPTURE(bmFifoWrite, idle_reader, false)
    ->RangeMultiplier(FRAME_LENGTH_MULT)
    ->Range(FRAME_LENGTH_MIN, FRAME_LENGTH_MAX)
    ->UseRealTime();

BENCHMARK_CAPTURE(bmFifoWrite, copying_reader, true)
    ->RangeMultiplier(FRAME_LENGTH_MULT)
    ->Range(FRAME_LENGTH_MIN, FRAME_LENGTH_MAX)
    ->UseRealTime();

BENCHMARK_CAPTURE(bmFifoRead, idle_writer, false)
    ->RangeMultiplier(FRAME_LENGTH_MULT)
    ->Range(FRAME_LENGTH_MIN, FRAME_LENGTH_MAX)
    ->UseRealTime();

BENCHMARK_CAPTURE(bmFifoRead, copying_writer, true)
    ->RangeMultiplier(FRAME_LENGTH_MULT)
    ->Range(FRAME_LENGTH_MIN, FRAME_LENGTH_MAX)
    ->UseRealTime();

}  // namespace

BENCHMARK_MAIN();
