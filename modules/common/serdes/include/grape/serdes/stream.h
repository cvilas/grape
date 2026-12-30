//=================================================================================================
// Copyright (C) 2024 GRAPE Contributors
//=================================================================================================

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>

#include "grape/compiler_attributes.h"
#include "grape/serdes/concepts.h"

namespace grape::serdes {

//=================================================================================================
/// @brief A generic interface to writable fixed-size data stream
/// @tparam MAX_SIZE Maximum number of bytes the buffer can hold
template <std::size_t MAX_SIZE>
class OutStream {
public:
  /// @brief Write data into stream buffer
  /// @param data data span to write
  /// @return true on success. false if buffer doesn't have enough space. Nothing is written if so.
  [[nodiscard]] constexpr auto write(std::span<const std::byte> data) -> bool {
    if (size_ + data.size() > MAX_SIZE) [[unlikely]] {
      return false;
    }
    std::ranges::copy(data, std::span{ buf_ }.subspan(size_).begin());
    size_ += data.size();
    return true;
  }

  /// @return Data written so far
  [[nodiscard]] constexpr auto data() const -> std::span<const std::byte> {
    return { buf_.data(), size_ };
  }

  /// @return Number of bytes written so far
  [[nodiscard]] constexpr auto size() const -> std::size_t {
    return size_;
  }

  /// Discard data written so far
  constexpr void reset() {
    size_ = 0U;
  }

private:
  std::size_t size_{ 0 };
  std::array<std::byte, MAX_SIZE> buf_{};
};

//=================================================================================================
/// A generic interface to a readable fixed-size data stream
class InStream {
public:
  /// Initialise
  /// @param data Serialised data to decode
  explicit constexpr InStream(std::span<const std::byte> data GRAPE_LIFETIMEBOUND) : data_(data) {
  }

  /// Reads bytes into user-provided location
  /// @param to user-provided stream with implicitly defined number of bytes to read
  /// @return true on success, false if stream doesn't contain the requested number of bytes.
  /// Nothing is read if so.
  [[nodiscard]] constexpr auto read(std::span<std::byte> to) -> bool {
    if (offset_ + to.size() > data_.size()) [[unlikely]] {
      return false;
    }
    std::ranges::copy(data_.subspan(offset_, to.size()), to.begin());
    offset_ += to.size();
    return true;
  }

  /// @return Number of bytes left to read
  [[nodiscard]] constexpr auto remaining() const -> std::size_t {
    return data_.size() - offset_;
  }

private:
  std::size_t offset_{ 0 };
  std::span<const std::byte> data_;
};

static_assert(WritableStream<OutStream<1>>);
static_assert(ReadableStream<InStream>);

}  // namespace grape::serdes
