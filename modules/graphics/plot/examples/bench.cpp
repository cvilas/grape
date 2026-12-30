//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

// Time to render a frame of a plot. Renders offscreen, so it needs no display and does not wait for
// one to refresh.

#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <format>
#include <tuple>
#include <vector>

#include <SDL3/SDL_hints.h>
#include <benchmark/benchmark.h>

#include "grape/plot/style.h"
#include "grape/plot/trace.h"
#include "grape/plot/window.h"

namespace {

using grape::plot::LineStyle;
using grape::plot::PointStyle;

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

//-------------------------------------------------------------------------------------------------
struct Style {
  LineStyle line;
  PointStyle point;
};

//-------------------------------------------------------------------------------------------------
// Frames of a plot with state.range(0) traces, each filled with state.range(1) samples
void bmRender(benchmark::State& state, const Style& style) {
  auto window = grape::plot::Window(1280, 800, "bench");
  auto traces = std::vector<grape::plot::Trace*>{};
  for (auto i = 0; i < state.range(0); ++i) {
    auto& trace = window.createTrace(std::format("trace {}", i));
    trace.setLineStyle(style.line);
    trace.setPointStyle(style.point);
    traces.push_back(&trace);
  }
  const auto render = [&window] {
    std::ignore = window.processEvents();
    window.render();
  };

  // Traces accept a limited number of samples per frame
  static constexpr auto SAMPLES_PER_FRAME = 500;
  for (auto i = 0; i < state.range(1); ++i) {
    const auto time = i * 1e-3;
    for (auto j = 0UZ; j < traces.size(); ++j) {
      const auto frequency = 0.3 + (0.1 * static_cast<double>(j));
      traces.at(j)->addData(
          { .x = time, .y = std::sin(time * frequency) + (0.1 * std::sin(time * 97.)) });
    }
    if (i % SAMPLES_PER_FRAME == SAMPLES_PER_FRAME - 1) {
      render();
    }
  }

  for (const auto st : state) {
    (void)st;
    render();
  }
}

constexpr auto LINES = Style{ .line = LineStyle::Line, .point = PointStyle::None };
constexpr auto STEPS = Style{ .line = LineStyle::Step, .point = PointStyle::None };
constexpr auto LOLLIPOPS = Style{ .line = LineStyle::Lollipop, .point = PointStyle::None };
constexpr auto DOTS = Style{ .line = LineStyle::None, .point = PointStyle::Dot };
constexpr auto STARS = Style{ .line = LineStyle::None, .point = PointStyle::Star };
constexpr auto CROSS_SQUARES = Style{ .line = LineStyle::None, .point = PointStyle::CrossSquare };

void setup(benchmark::Benchmark* bench) {
  bench->ArgNames({ "traces", "samples" })
      ->Unit(benchmark::kMillisecond)
      ->MeasureProcessCPUTime()
      ->UseRealTime();
}

BENCHMARK_CAPTURE(bmRender, lines, LINES)
    ->Args({ 8, 500 })
    ->Args({ 32, 500 })
    ->Args({ 8, 65'000 })
    ->Apply(setup);
BENCHMARK_CAPTURE(bmRender, steps, STEPS)->Args({ 8, 65'000 })->Apply(setup);
BENCHMARK_CAPTURE(bmRender, lollipops, LOLLIPOPS)->Args({ 3, 65'000 })->Apply(setup);
BENCHMARK_CAPTURE(bmRender, dots, DOTS)->Args({ 3, 65'000 })->Apply(setup);
BENCHMARK_CAPTURE(bmRender, stars, STARS)->Args({ 3, 65'000 })->Apply(setup);
BENCHMARK_CAPTURE(bmRender, cross_squares, CROSS_SQUARES)->Args({ 3, 65'000 })->Apply(setup);

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace

//-------------------------------------------------------------------------------------------------
auto main(int argc, char** argv) -> int {
  SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
  benchmark::Initialize(&argc, argv);
  if (benchmark::ReportUnrecognizedArguments(argc, argv)) {
    return EXIT_FAILURE;
  }
  benchmark::RunSpecifiedBenchmarks();
  benchmark::Shutdown();
  return EXIT_SUCCESS;
}
