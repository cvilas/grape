//=================================================================================================
// Copyright (C) 2024 GRAPE Contributors
//=================================================================================================

// Compile-time tests: a failure breaks the build

#include <algorithm>
#include <array>
#include <cstddef>

#include "grape/serdes/stream.h"

namespace {

constexpr auto ONE_TWO = std::array{ std::byte{ 1 }, std::byte{ 2 } };
constexpr auto THREE = std::array{ std::byte{ 3 } };

// OutStream: a write that doesn't fit leaves the stream unchanged
static_assert([] {
  auto out = grape::serdes::OutStream<3>{};
  const auto starts_empty = out.size() == 0 and out.data().empty();
  const auto fits = out.write(ONE_TWO);
  const auto overflows = not out.write(ONE_TWO) and std::ranges::equal(out.data(), ONE_TWO);
  const auto fills = out.write(THREE) and out.size() == 3 and not out.write(THREE);
  out.reset();
  return starts_empty and fits and overflows and fills and out.size() == 0 and out.write(THREE) and
         std::ranges::equal(out.data(), THREE);
}());

// InStream: a read of more than what's left leaves the stream unchanged
static_assert([] {
  constexpr auto SOURCE = std::array{ std::byte{ 1 }, std::byte{ 2 }, std::byte{ 3 } };
  auto in = grape::serdes::InStream(SOURCE);
  auto two = std::array<std::byte, 2>{};
  auto one = std::array<std::byte, 1>{};
  return in.remaining() == 3 and in.read(two) and two == ONE_TWO and  //
         not in.read(two) and in.remaining() == 1 and                 //
         in.read(one) and one == THREE and in.remaining() == 0 and not in.read(one);
}());

}  // namespace
