//=================================================================================================
// Copyright (C) 2024 GRAPE Contributors
//=================================================================================================

#pragma once

#include <bit>  // for endian check
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>

namespace grape::serdes {

//-------------------------------------------------------------------------------------------------
// Concept for buffer streams
template <typename Stream>
concept WritableStream = requires(Stream strm, std::span<const std::byte> data) {
  { strm.write(data) } -> std::same_as<bool>;
  /* Writes all of 'data' into the stream. Returns false on failure */
};

template <typename Stream>
concept ReadableStream = requires(Stream strm, std::span<std::byte> data) {
  { strm.read(data) } -> std::same_as<bool>;
  /* Fills 'data' from the stream. Returns false on failure */
  { strm.remaining() } -> std::same_as<std::size_t>;
  /* Returns the number of bytes left to read */
};

//-------------------------------------------------------------------------------------------------
// Concept for types encoded as their object representation: integer, float, char, bool and enum.
// The representation of long double depends on the platform.
template <typename T>
concept Scalar = (std::is_arithmetic_v<T> && not std::same_as<T, long double>) || std::is_enum_v<T>;

// Some preconditions for interoperability
static_assert(sizeof(float) == 4);
static_assert(sizeof(double) == 2 * sizeof(float));
static_assert(sizeof(std::size_t) == sizeof(std::uint64_t));
static_assert(std::endian::native == std::endian::little);

}  // namespace grape::serdes
