//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

// Times each stage from a scene file to an image: load, set scene, sort, and draw frames while the
// camera orbits. Renders offscreen, so it needs no display and does not wait for one to refresh.
//
// Uses generated scenes. To use scene files instead: grape_splat_bench <file>...

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <format>
#include <functional>
#include <memory>
#include <random>
#include <span>
#include <string>
#include <tuple>
#include <vector>

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_video.h>
#include <benchmark/benchmark.h>

#include "grape/exception.h"
#include "grape/splat/depth_sort.h"
#include "grape/splat/examiner_camera.h"
#include "grape/splat/file_io.h"
#include "grape/splat/math.h"
#include "grape/splat/splat.h"
#include "grape/splat/viewer.h"

namespace {

using grape::splat::Splat;
using grape::splat::Vec3;
using Splats = std::vector<Splat>;

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

//-------------------------------------------------------------------------------------------------
// A ball of splats, all of the given scale. Points if the scale is zero.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
auto makeScene(std::size_t count, float scale) -> Splats {
  auto generator = std::mt19937{ 1 };  // NOLINT(bugprone-random-generator-seed,cert-*)
  auto normal = std::normal_distribution<float>{};
  auto splats = Splats(count);
  for (auto& splat : splats) {
    splat.position = Vec3{ normal(generator), normal(generator), normal(generator) };
    splat.scale = Vec3{ scale, scale, 2.F * scale };
    splat.color = { .r = 200, .g = 100, .b = 50, .a = 200 };
  }
  return splats;
}

//-------------------------------------------------------------------------------------------------
auto loadScene(const std::string& path) -> Splats {
  auto scene = grape::splat::load(path);
  if (not scene) {
    grape::panic(std::format("Unable to load {}", path));
  }
  return std::move(scene->splats);
}

//-------------------------------------------------------------------------------------------------
void bmLoad(benchmark::State& state, const char* path) {
  for (const auto st : state) {
    (void)st;
    benchmark::DoNotOptimize(loadScene(path));
  }
}

//-------------------------------------------------------------------------------------------------
void bmSetScene(benchmark::State& state, const Splats& splats) {
  auto viewer = grape::splat::Viewer({});
  for (const auto st : state) {
    (void)st;
    state.PauseTiming();
    auto scene = splats;
    state.ResumeTiming();
    viewer.setScene(std::move(scene));
  }
}

//-------------------------------------------------------------------------------------------------
void bmSort(benchmark::State& state, const Splats& splats) {
  auto positions = std::vector<Vec3>{};
  positions.reserve(splats.size());
  for (const auto& splat : splats) {
    positions.push_back(splat.position);
  }
  const auto bounds = grape::splat::computeBounds(positions);
  auto camera = grape::splat::ExaminerCamera{};
  camera.viewAll(bounds.center, bounds.radius, Vec3{ 0.F, -1.F, 0.F });
  auto sorter = grape::splat::DepthSorter{};
  for (const auto st : state) {
    (void)st;
    camera.trackball(0.F, 0.F, 0.01F, 0.F, 1.F);
    benchmark::DoNotOptimize(sorter.sort(positions, camera.viewMatrix()));
  }
}

//-------------------------------------------------------------------------------------------------
// Frames drawn while dragging the pointer to rotate the scene
void bmOrbit(benchmark::State& state, const Splats& splats) {
  auto viewer = grape::splat::Viewer({ .width = 1920, .height = 1200 });
  viewer.setScene(splats);

  auto num_windows = 0;
  const auto windows =
      std::unique_ptr<SDL_Window*, decltype(&SDL_free)>(SDL_GetWindows(&num_windows), SDL_free);
  if (num_windows != 1) {
    grape::panic("Expected one window");
  }
  const auto window_id = SDL_GetWindowID(*windows);
  auto press = SDL_Event{};
  press.button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
  press.button.windowID = window_id;
  press.button.button = SDL_BUTTON_LEFT;
  SDL_PushEvent(&press);

  auto phase = 0.F;
  const auto draw = [&] {
    phase += 0.01F;
    auto motion = SDL_Event{};
    motion.motion.type = SDL_EVENT_MOUSE_MOTION;
    motion.motion.windowID = window_id;
    motion.motion.x = 960.F + (300.F * std::sin(phase));
    motion.motion.y = 600.F;
    motion.motion.xrel = 3.F * std::cos(phase);
    SDL_PushEvent(&motion);
    std::ignore = viewer.processEvents();
    viewer.render();
  };
  // Until the scene is on screen, and clock speeds have settled
  static constexpr auto WARM_UP_TIME = std::chrono::seconds(1);
  const auto start = std::chrono::steady_clock::now();
  while (std::chrono::steady_clock::now() - start < WARM_UP_TIME) {
    draw();
  }
  for (const auto st : state) {
    (void)st;
    draw();
  }
}

//-------------------------------------------------------------------------------------------------
auto add(const std::string& name, const std::function<void(benchmark::State&)>& function)
    -> benchmark::Benchmark* {
  return benchmark::RegisterBenchmark(name, function)
      ->Unit(benchmark::kMillisecond)
      ->MeasureProcessCPUTime()
      ->UseRealTime();
}

//-------------------------------------------------------------------------------------------------
void addScene(const std::string& name, Splats scene) {
  const auto splats = std::make_shared<const Splats>(std::move(scene));
  add("bmSetScene/" + name, [splats](auto& state) { bmSetScene(state, *splats); });
  if (not grape::splat::isPointCloud(*splats)) {
    add("bmSort/" + name, [splats](auto& state) { bmSort(state, *splats); });
  }
  static constexpr auto NUM_FRAMES = 50;
  add("bmOrbit/" + name, [splats](auto& state) {
    bmOrbit(state, *splats);
  })->Iterations(NUM_FRAMES);
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace

//-------------------------------------------------------------------------------------------------
auto main(int argc, char** argv) -> int {
  try {
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
    benchmark::Initialize(&argc, argv);
    const auto files = std::span{ argv, static_cast<std::size_t>(argc) }.subspan(1);
    for (const auto* const file : files) {
      const auto name = std::filesystem::path{ file }.filename().string();
      add("bmLoad/" + name, [file](auto& state) { bmLoad(state, file); });
      addScene(name, loadScene(file));
    }
    if (files.empty()) {
      // NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)
      addScene("gaussians_1M", makeScene(1'000'000, 0.005F));
      addScene("gaussians_5M", makeScene(5'000'000, 0.005F));
      addScene("points_10M", makeScene(10'000'000, 0.F));
      // NOLINTEND(cppcoreguidelines-avoid-magic-numbers)
    }
    benchmark::RunSpecifiedBenchmarks();
    benchmark::Shutdown();
    return EXIT_SUCCESS;
  } catch (const std::exception& ex) {
    (void)std::fputs(ex.what(), stderr);  // C I/O cannot throw, unlike std::println
    return EXIT_FAILURE;
  } catch (...) {
    return EXIT_FAILURE;
  }
}
