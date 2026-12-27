//=================================================================================================
// Copyright (C) 2024 GRAPE Contributors
//=================================================================================================

// Compile-time tests: a failure breaks the build

#include <array>
#include <cstddef>
#include <span>
#include <string_view>

#include "grape/serdes/stream.h"

namespace {

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

template <std::size_t N>
constexpr auto toBytes(const char (&str)[N]) -> std::array<std::byte, N - 1> {  // NOLINT
  auto bytes = std::array<std::byte, N - 1>{};
  for (auto i = 0UZ; i < bytes.size(); ++i) {
    bytes.at(i) = static_cast<std::byte>(str[i]);
  }
  return bytes;
}

template <std::size_t N>
constexpr auto toString(std::span<const std::byte, N> bytes) -> std::array<char, N> {
  auto str = std::array<char, N>{};
  for (auto i = 0UZ; i < N; ++i) {
    str.at(i) = static_cast<char>(bytes[i]);
  }
  return str;
}

// OutStream: initial state, write, overflow, rewind and reset
static_assert([] {
  grape::serdes::OutStream<10> out;
  if (out.size() != 0 or out.capacity() != 10) {
    return false;
  }
  constexpr auto HELLO = toBytes("Hello");
  if (not out.write(HELLO) or out.size() != 5 or not std::ranges::equal(out.data(), HELLO)) {
    return false;
  }
  constexpr auto FULL = toBytes("HelloWorld");
  out.reset();
  constexpr auto BANG = toBytes("!");
  if (not out.write(FULL) or out.write(BANG) or out.size() != 10) {
    return false;
  }
  out.rewind(5);
  if (out.size() != 5) {
    return false;
  }
  out.reset();
  return out.size() == 0;
}());

// InStream: initial state, read, underflow, rewind and reset
static_assert([] {
  constexpr auto SOURCE = toBytes("HelloWorld");
  grape::serdes::InStream in(SOURCE);
  if (in.size() != 10) {
    return false;
  }
  auto hello = std::array<std::byte, 5>{};
  if (not in.read(hello) or hello != toBytes("Hello")) {
    return false;
  }
  in.rewind(3);
  auto llo = std::array<std::byte, 3>{};
  if (not in.read(llo) or llo != toBytes("llo")) {
    return false;
  }
  in.reset();
  auto again = std::array<std::byte, 5>{};
  if (not in.read(again) or again != toBytes("Hello")) {
    return false;
  }
  auto rest = std::array<std::byte, 5>{};
  auto extra = std::array<std::byte, 1>{};
  return in.read(rest) and not in.read(extra);
}());

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
