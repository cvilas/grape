//=================================================================================================
// Copyright (C) 2024 GRAPE Contributors
//=================================================================================================

#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <functional>
#include <span>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "grape/compiler_attributes.h"
#include "grape/serdes/concepts.h"

namespace grape::serdes {

namespace detail {

/// Concept defines aggregate types on which variadic structured bindings can be applied
template <typename T>
concept SerializableAggregate = std::is_aggregate_v<std::remove_cvref_t<T>> &&
                                not HasCodec<std::remove_cvref_t<T>> && requires(T&& value) {
                                  []<typename U>(U& obj) constexpr {
                                    auto&& [... fields] = obj;
                                    ((void)fields, ...);
                                  }(std::forward<T>(value));
                                };

/// True if packing T field by field yields the bytes it has in memory, so it can be copied as a
/// block. False for bool, as only 0 and 1 are valid when unpacking.
template <typename T>
constexpr bool IS_BLOCK = Scalar<T> && not std::same_as<T, bool>;

template <typename Rep, typename Period>
constexpr bool IS_BLOCK<std::chrono::duration<Rep, Period>> = IS_BLOCK<Rep>;

template <typename Clock, typename Duration>
constexpr bool IS_BLOCK<std::chrono::time_point<Clock, Duration>> = IS_BLOCK<Duration>;

template <typename T, std::size_t N>
constexpr bool IS_BLOCK<std::array<T, N>> = (N > 0) && IS_BLOCK<T>;

template <typename T>
  requires(SerializableAggregate<const T&> && std::is_trivially_copyable_v<T>)
constexpr bool IS_BLOCK<T> = decltype([](const T& value) {
  const auto& [... fields] = value;
  static constexpr auto HAS_PADDING = (sizeof(fields) + ... + 0UZ) != sizeof(T);
  return std::bool_constant<not HAS_PADDING &&
                            (... && IS_BLOCK<std::remove_const_t<decltype(fields)>>)>{};
}(std::declval<const T&>()))::value;

}  // namespace detail

//=================================================================================================
/// @brief Simple serialiser that just packs bytes into a stream buffer
///
/// Supports scalars, enums, std::string, std::chrono durations and time points, and std::array,
/// std::vector, std::variant, aggregates of supported types, and classes with a Codec.
///
/// If packing fails, the stream may contain part of the value.
/// @tparam Stream Writable stream buffer
template <WritableStream Stream>
class Serialiser {
public:
  /// Initialise with a stream buffer
  /// @param stream The output stream buffer to encode data into
  explicit constexpr Serialiser(Stream& stream GRAPE_LIFETIMEBOUND) : stream_(stream) {
  }

  template <Scalar T>
  [[nodiscard]] constexpr auto pack(const T& value) -> bool {
    if consteval {  // std::as_bytes is not constexpr
      return stream_.write(std::bit_cast<std::array<std::byte, sizeof(T)>>(value));
    } else {
      return stream_.write(std::as_bytes(std::span<const T, 1>(&value, 1)));
    }
  }

  // A template, so that types that convert to std::string are not packed as one
  template <std::same_as<std::string> T>
  [[nodiscard]] constexpr auto pack(const T& value) -> bool {
    return this->pack(value.size()) && packElements(std::span{ value });
  }

  template <typename Rep, typename Period>
  [[nodiscard]] constexpr auto pack(const std::chrono::duration<Rep, Period>& value) -> bool {
    return this->pack(value.count());
  }

  template <typename Clock, typename Duration>
  [[nodiscard]] constexpr auto pack(const std::chrono::time_point<Clock, Duration>& value) -> bool {
    return this->pack(value.time_since_epoch());
  }

  template <typename T>
  [[nodiscard]] constexpr auto pack(const std::vector<T>& value) -> bool {
    return this->pack(value.size()) && packElements(std::span{ value });
  }

  template <typename T, std::size_t N>
  [[nodiscard]] constexpr auto pack(const std::array<T, N>& value) -> bool {
    return packElements(std::span{ value });
  }

  template <typename... Types>
  [[nodiscard]] constexpr auto pack(const std::variant<Types...>& value) -> bool {
    return this->pack(value.index()) &&
           std::visit([this](const auto& val) { return this->pack(val); }, value);
  }

  template <HasCodec T>
  [[nodiscard]] constexpr auto pack(const T& value) -> bool {
    return this->pack(Codec<T>::encode(value));
  }

  template <typename T>
    requires detail::SerializableAggregate<const T&>
  [[nodiscard]] constexpr auto pack(const T& value) -> bool {
    if constexpr (detail::IS_BLOCK<T>) {
      if !consteval {
        return stream_.write(std::as_bytes(std::span<const T, 1>(&value, 1)));
      }
    }
    const auto& [... fields] = value;
    // NOLINTNEXTLINE(clang-analyzer-core.CallAndMessage)
    return (... && this->pack(fields));
  }

private:
  template <typename T, std::size_t N>
  [[nodiscard]] constexpr auto packElements(std::span<const T, N> data) -> bool {
    if constexpr (detail::IS_BLOCK<T> || std::same_as<T, bool>) {
      if !consteval {
        return stream_.write(std::as_bytes(data));
      }
    }
    return std::ranges::all_of(data, [this](const T& element) { return this->pack(element); });
  }

  Stream& stream_;  // NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
};

template <WritableStream Stream>
Serialiser(Stream&) -> Serialiser<Stream>;

//=================================================================================================
/// Deserialises data encoded with Serialiser class
///
/// If unpacking fails, part of the value may have been read from the stream and assigned.
template <ReadableStream Stream>
class Deserialiser {
public:
  /// Initialise
  /// @param stream Serialised data to decode
  explicit constexpr Deserialiser(Stream& stream GRAPE_LIFETIMEBOUND) : stream_(stream) {
  }

  template <Scalar T>
  [[nodiscard]] constexpr auto unpack(T& value) -> bool {
    if constexpr (detail::IS_BLOCK<T>) {
      if !consteval {  // std::as_writable_bytes is not constexpr
        return stream_.read(std::as_writable_bytes(std::span<T, 1>(&value, 1)));
      }
    }
    auto raw = std::array<std::byte, sizeof(T)>{};
    if (not stream_.read(raw) || (std::same_as<T, bool> && not isBool(raw))) {
      return false;
    }
    value = std::bit_cast<T>(raw);
    return true;
  }

  template <std::same_as<std::string> T>
  [[nodiscard]] constexpr auto unpack(T& value) -> bool {
    return unpackSize(value) && unpackElements(std::span{ value });
  }

  template <typename Rep, typename Period>
  [[nodiscard]] constexpr auto unpack(std::chrono::duration<Rep, Period>& value) -> bool {
    auto raw = Rep{};
    if (not this->unpack(raw)) {
      return false;
    }
    value = std::chrono::duration<Rep, Period>{ raw };
    return true;
  }

  template <typename Clock, typename Duration>
  [[nodiscard]] constexpr auto unpack(std::chrono::time_point<Clock, Duration>& value) -> bool {
    auto duration = Duration{};
    if (not this->unpack(duration)) {
      return false;
    }
    value = std::chrono::time_point<Clock, Duration>{ duration };
    return true;
  }

  template <typename T>
  [[nodiscard]] constexpr auto unpack(std::vector<T>& value) -> bool {
    return unpackSize(value) && unpackElements(std::span{ value });
  }

  template <typename T, std::size_t N>
  [[nodiscard]] constexpr auto unpack(std::array<T, N>& value) -> bool {
    return unpackElements(std::span{ value });
  }

  template <typename... Types>
  [[nodiscard]] constexpr auto unpack(std::variant<Types...>& value) -> bool {
    auto index = std::size_t{};
    if (not this->unpack(index)) {
      return false;
    }
    using Variant = std::variant<Types...>;
    using UnpackFn = bool (*)(Deserialiser&, Variant&);
    static constexpr auto UNPACK_ALTERNATIVE =
        std::array<UnpackFn, sizeof...(Types)>{ [](Deserialiser& self, Variant& to) -> bool {
          auto alternative = Types{};
          if (not self.unpack(alternative)) {
            return false;
          }
          to = std::move(alternative);
          return true;
        }... };
    return index < UNPACK_ALTERNATIVE.size() && UNPACK_ALTERNATIVE.at(index)(*this, value);
  }

  /// Fails if the codec finds the data invalid
  template <HasCodec T>
  [[nodiscard]] constexpr auto unpack(T& value) -> bool {
    auto encoded = std::remove_cvref_t<decltype(Codec<T>::encode(value))>{};
    if (not this->unpack(encoded)) {
      return false;
    }
    const auto decoded = Codec<T>::decode(encoded);
    if (not decoded) {
      return false;
    }
    value = *decoded;
    return true;
  }

  template <typename T>
    requires detail::SerializableAggregate<T&>
  [[nodiscard]] constexpr auto unpack(T& value) -> bool {
    if constexpr (detail::IS_BLOCK<T>) {
      if !consteval {
        return stream_.read(std::as_writable_bytes(std::span<T, 1>(&value, 1)));
      }
    }
    auto& [... fields] = value;
    // NOLINTNEXTLINE(clang-analyzer-core.CallAndMessage)
    return (... && this->unpack(fields));
  }

private:
  /// Resizes the container to the size in the stream. Fails if the stream has too little data left
  /// for that many elements, so that corrupt sizes don't allocate.
  template <typename Container>
  [[nodiscard]] constexpr auto unpackSize(Container& value) -> bool {
    using T = Container::value_type;
    static constexpr auto MIN_ELEMENT_SIZE = Scalar<T> ? sizeof(T) : 1UZ;
    auto size = std::size_t{};
    if (not this->unpack(size) || size > stream_.remaining() / MIN_ELEMENT_SIZE) {
      return false;
    }
    value.resize(size);
    return true;
  }

  template <typename T, std::size_t N>
  [[nodiscard]] constexpr auto unpackElements(std::span<T, N> data) -> bool {
    if constexpr (detail::IS_BLOCK<T>) {
      if !consteval {
        return stream_.read(std::as_writable_bytes(data));
      }
    }
    if constexpr (std::same_as<T, bool>) {
      if !consteval {
        const auto bytes = std::as_writable_bytes(data);
        if (not stream_.read(bytes)) {
          return false;
        }
        if (not isBool(bytes)) {
          std::ranges::fill(bytes, std::byte{ 0 });
          return false;
        }
        return true;
      }
    }
    return std::ranges::all_of(data, [this](T& element) { return this->unpack(element); });
  }

  /// @return true if every byte is a valid bool: 0 or 1
  [[nodiscard]] static constexpr auto isBool(std::span<const std::byte> bytes) -> bool {
    return std::ranges::fold_left(bytes, std::byte{ 0 }, std::bit_or{}) <= std::byte{ 1 };
  }

  Stream& stream_;  // NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
};

template <ReadableStream Stream>
Deserialiser(Stream&) -> Deserialiser<Stream>;

}  // namespace grape::serdes
