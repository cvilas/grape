//=================================================================================================
// Copyright (C) 2024 GRAPE Contributors
//=================================================================================================

#pragma once

#include <algorithm>
#include <array>
#include <format>
#include <span>
#include <string_view>

#include "grape/compiler_attributes.h"

namespace grape {

//=================================================================================================
/// Fixed size string
///
/// This is an alternative to std::string for low latency applications. The implementation avoids
/// memory allocation, and can be used with std::string_view. See examples and tests for usage.
///
/// @tparam CharT Character type. Some examples are char, wchar_t, char8_t, char16_t, char32_t
/// @tparam Traits Traits class for the character type
/// @tparam N Total buffer capacity in characters, including the terminating null character.
///           For example, N=64 stores at most 63 characters, occupying exactly 64 bytes.
template <typename CharT, std::size_t N, typename Traits = std::char_traits<CharT>>
class BasicFixedString {
public:
  constexpr BasicFixedString() noexcept = default;

  template <std::size_t M>
  // NOLINTNEXTLINE(cppcoreguidelines-avoid-c-arrays)
  consteval explicit BasicFixedString(const CharT (&str)[M]) {
    const auto length = std::min(M - 1, N - 1);
    Traits::copy(data_.data(), str, length);
    data_.at(length) = '\0';
  }

  constexpr explicit BasicFixedString(const CharT* str) {
    const auto length = std::min(Traits::length(str), N - 1);
    Traits::copy(data_.data(), str, length);
    data_.at(length) = '\0';
  }

  constexpr explicit BasicFixedString(std::nullptr_t) =
      delete ("Construction from nullptr is not allowed");

  constexpr explicit BasicFixedString(std::basic_string_view<CharT, Traits> sv) {
    const auto length = std::min(sv.size(), N - 1);
    std::copy_n(sv.begin(), length, data_.data());
    data_.at(length) = '\0';
  }

  /// Constructs a formatted string
  /// @param fmt format string (see std::format)
  /// @param args Arguments to format
  template <typename... Args>
  explicit BasicFixedString(const std::format_string<Args...> fmt, Args&&... args) {
    const auto result = std::format_to_n(data_.data(), N - 1, fmt, std::forward<Args>(args)...);
    data_.at(std::min(N - 1, static_cast<std::size_t>(result.size))) = '\0';
  }

  [[nodiscard]] constexpr auto cStr() const noexcept GRAPE_LIFETIMEBOUND -> const CharT* {
    return data_.data();
  }

  [[nodiscard]] constexpr auto data() const noexcept GRAPE_LIFETIMEBOUND -> const CharT* {
    return data_.data();
  }

  [[nodiscard]] constexpr auto str() const noexcept -> std::basic_string_view<CharT, Traits> {
    return std::basic_string_view<CharT, Traits>(data_.data(), length());
  }

  [[nodiscard]] constexpr auto length() const noexcept {
    return Traits::length(data_.data());
  }

  [[nodiscard]] constexpr auto maxSize() const noexcept {
    return N - 1;
  }

  [[nodiscard]] constexpr auto empty() const noexcept {
    return (length() == 0);
  }

  constexpr void clear() noexcept {
    data_.fill('\0');
  }

  constexpr void append(const CharT* str) {
    append(str, Traits::length(str));
  }

  constexpr void append(const CharT* str, std::size_t len) {
    const auto current_length = length();
    const auto length_to_copy = std::min(len, (N - 1 - current_length));
    const auto source = std::span<const CharT>{ str, length_to_copy };
    const auto destination = std::span{ data_ }.subspan(current_length, length_to_copy);
    std::ranges::copy(source, destination.begin());
    data_.at(current_length + length_to_copy) = '\0';
  }

  /// implemented as a member to avoid implicit conversion
  [[nodiscard]] constexpr auto operator==(const BasicFixedString& rhs) const -> bool {
    return (data_ == rhs.data_);
  }

  [[nodiscard]] constexpr auto operator!=(const BasicFixedString& rhs) const -> bool {
    return !(*this == rhs);
  }

  constexpr void swap(BasicFixedString& rhs) noexcept {
    std::swap(data_, rhs.data_);
  }

private:
  static_assert(N > 0, "Buffer capacity must include space for the null terminator");
  std::array<CharT, N> data_{};
};

template <class CharT, std::size_t N, class Traits = std::char_traits<CharT>>
constexpr void swap(const BasicFixedString<CharT, N>& lhs,
                    const BasicFixedString<CharT, N>& rhs) noexcept {
  rhs.swap(lhs);
}

template <std::size_t max_length>
using FixedString = BasicFixedString<char, max_length>;

// Checks to ensure suitability in realtime context
static_assert(std::is_trivially_copyable_v<FixedString<1>>);
static_assert(std::is_nothrow_copy_constructible_v<FixedString<1>>);
static_assert(std::is_nothrow_move_constructible_v<FixedString<1>>);
static_assert(std::is_nothrow_copy_assignable_v<FixedString<1>>);
static_assert(std::is_nothrow_move_assignable_v<FixedString<1>>);
static_assert(std::is_nothrow_destructible_v<FixedString<1>>);

}  // namespace grape
