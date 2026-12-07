//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <array>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <expected>
#include <span>
#include <set>
#include <string>
#include <vector>

#include "grape/probe/signal.h"
#include "grape/probe/type_id.h"
#include "grape/serdes/serdes.h"
#include "grape/serdes/stream.h"

namespace grape::qmotor::wire {

inline constexpr std::size_t MAX_SIGNALS = 128;
inline constexpr std::size_t MAX_VALUES = 65'536;
inline constexpr std::size_t MAX_WIRE_BYTES = 1'048'576;
inline constexpr std::size_t MAX_NAME_LENGTH = grape::probe::Signal::MAX_NAME_LENGTH;
inline constexpr std::uint32_t VERSION = 1;

struct SignalInfo {
  std::string name;
  grape::probe::TypeId type{};
  grape::probe::Signal::Role role{};
  std::uint32_t elements{};
};

struct Metadata {
  std::string program;
  std::uint8_t state{};
  std::uint64_t dropped_snapshots{};
  std::vector<SignalInfo> signals;
};

struct Snapshot {
  std::uint64_t sequence{};
  double time{};
  std::vector<double> values;
};

enum class Command : std::uint8_t { Start, Stop, SetDouble };

struct ControlMessage {
  Command command{};
  std::string name;
  double value{};
};

template <std::size_t Capacity, typename T>
auto encode(const T& message) -> std::expected<std::vector<std::byte>, std::string> {
  auto output = grape::serdes::OutStream<Capacity>{};
  auto serialiser = grape::serdes::Serialiser(output);
  if (not serialiser.pack(message)) {
    return std::unexpected("IPC message exceeds wire capacity");
  }
  const auto data = output.data();
  return std::vector<std::byte>(data.begin(), data.end());
}

template <typename T>
auto decode(std::span<const std::byte> bytes, T& message) -> bool {
  if (bytes.size_bytes() > MAX_WIRE_BYTES) {
    return false;
  }
  auto input = grape::serdes::InStream(bytes);
  auto deserialiser = grape::serdes::Deserialiser(input);
  return deserialiser.unpack(message);
}

inline auto encode(const Metadata& message) -> std::expected<std::vector<std::byte>, std::string> {
  if (message.signals.size() > MAX_SIGNALS) {
    return std::unexpected("Too many control-program signals");
  }
  auto output = grape::serdes::OutStream<MAX_WIRE_BYTES>{};
  auto serialiser = grape::serdes::Serialiser(output);
  const auto version = VERSION;
  const auto count = static_cast<std::uint32_t>(message.signals.size());
  if (message.program.size() >= MAX_NAME_LENGTH) {
    return std::unexpected("Control-program name is too long");
  }
  auto program_name = std::array<char, MAX_NAME_LENGTH>{};
  std::ranges::copy(message.program, program_name.begin());
  if (not serialiser.pack(version) || not serialiser.pack(program_name) ||
      not serialiser.pack(message.state) ||
      not serialiser.pack(message.dropped_snapshots) || not serialiser.pack(count)) {
    return std::unexpected("Unable to encode qmotor metadata header");
  }
  for (const auto& signal : message.signals) {
    if (signal.name.empty() || signal.name.size() >= MAX_NAME_LENGTH || signal.elements == 0 ||
        signal.elements > MAX_VALUES) {
      return std::unexpected("Invalid qmotor signal metadata");
    }
    auto signal_name = std::array<char, MAX_NAME_LENGTH>{};
    std::ranges::copy(signal.name, signal_name.begin());
    const auto name_length = static_cast<std::uint8_t>(signal.name.size());
    const auto type = static_cast<std::uint8_t>(signal.type);
    const auto role = static_cast<std::uint8_t>(signal.role);
    if (not serialiser.pack(name_length) || not serialiser.pack(signal_name) ||
        not serialiser.pack(type) || not serialiser.pack(role) ||
        not serialiser.pack(signal.elements)) {
      return std::unexpected("Unable to encode qmotor signal metadata");
    }
  }
  const auto data = output.data();
  return std::vector<std::byte>(data.begin(), data.end());
}

inline auto decode(std::span<const std::byte> bytes, Metadata& message) -> bool {
  if (bytes.size_bytes() > MAX_WIRE_BYTES) {
    return false;
  }
  auto input = grape::serdes::InStream(bytes);
  auto deserialiser = grape::serdes::Deserialiser(input);
  auto version = std::uint32_t{};
  auto count = std::uint32_t{};
  auto program_name = std::array<char, MAX_NAME_LENGTH>{};
  if (not deserialiser.unpack(version) || version != VERSION ||
      not deserialiser.unpack(program_name) ||
      not deserialiser.unpack(message.state) ||
      not deserialiser.unpack(message.dropped_snapshots) || not deserialiser.unpack(count) ||
      count > MAX_SIGNALS) {
    return false;
  }
  constexpr auto HEADER_SIZE = sizeof(std::uint32_t) + MAX_NAME_LENGTH + sizeof(std::uint8_t) +
                               sizeof(std::uint64_t) + sizeof(std::uint32_t);
  constexpr auto SIGNAL_SIZE = sizeof(std::uint8_t) + MAX_NAME_LENGTH + 2 * sizeof(std::uint8_t) +
                               sizeof(std::uint32_t);
  if (bytes.size_bytes() != HEADER_SIZE + (static_cast<std::size_t>(count) * SIGNAL_SIZE)) {
    return false;
  }
  const auto program_end = std::ranges::find(program_name, '\0');
  if (program_end == program_name.end() ||
      not std::ranges::all_of(
          std::span(program_name).subspan(static_cast<std::size_t>(program_end -
                                                                    program_name.begin())),
          [](char ch) { return ch == '\0'; }) ||
      message.state > 4) {
    return false;
  }
  message.program.assign(program_name.begin(), program_end);
  auto signals = std::vector<SignalInfo>{};
  signals.reserve(count);
  auto names = std::set<std::string>{};
  auto total_elements = std::size_t{};
  for (auto index = 0U; index < count; ++index) {
    auto name_length = std::uint8_t{};
    auto type = std::uint8_t{};
    auto role = std::uint8_t{};
    auto elements = std::uint32_t{};
    auto signal_name = std::array<char, MAX_NAME_LENGTH>{};
    auto signal = SignalInfo{};
    if (not deserialiser.unpack(name_length) || name_length == 0 ||
        name_length >= MAX_NAME_LENGTH || not deserialiser.unpack(signal_name)) {
      return false;
    }
    if (signal_name.at(name_length) != '\0' ||
        not std::ranges::all_of(std::span(signal_name).subspan(name_length + 1),
                                [](char ch) { return ch == '\0'; })) {
      return false;
    }
    signal.name.assign(signal_name.begin(), signal_name.begin() + name_length);
    if (not deserialiser.unpack(type) ||
        type > static_cast<std::uint8_t>(grape::probe::TypeId::Float64) ||
        not deserialiser.unpack(role) ||
        role > static_cast<std::uint8_t>(grape::probe::Signal::Role::Control) ||
        not deserialiser.unpack(elements) || elements == 0 ||
        elements > MAX_VALUES ||
        total_elements + elements > MAX_VALUES) {
      return false;
    }
    signal.type = static_cast<grape::probe::TypeId>(type);
    signal.role = static_cast<grape::probe::Signal::Role>(role);
    signal.elements = elements;
    total_elements += elements;
    if (not names.insert(signal.name).second) {
      return false;
    }
    signals.push_back(std::move(signal));
  }
  message.signals = std::move(signals);
  return true;
}

inline auto encode(const Snapshot& message) -> std::expected<std::vector<std::byte>, std::string> {
  if (message.values.size() > MAX_VALUES) {
    return std::unexpected("Too many qmotor values in snapshot");
  }
  auto output = grape::serdes::OutStream<MAX_WIRE_BYTES>{};
  auto serialiser = grape::serdes::Serialiser(output);
  const auto count = static_cast<std::uint32_t>(message.values.size());
  if (not serialiser.pack(message.sequence) || not serialiser.pack(message.time) ||
      not serialiser.pack(count)) {
    return std::unexpected("Unable to encode qmotor snapshot");
  }
  for (const auto value : message.values) {
    if (not serialiser.pack(value)) {
      return std::unexpected("Unable to encode qmotor snapshot values");
    }
  }
  const auto data = output.data();
  return std::vector<std::byte>(data.begin(), data.end());
}

inline auto decode(std::span<const std::byte> bytes, Snapshot& message) -> bool {
  constexpr auto HEADER_SIZE = sizeof(std::uint64_t) + sizeof(double) + sizeof(std::uint32_t);
  if (bytes.size_bytes() < HEADER_SIZE || bytes.size_bytes() > MAX_WIRE_BYTES) {
    return false;
  }
  auto input = grape::serdes::InStream(bytes);
  auto deserialiser = grape::serdes::Deserialiser(input);
  auto count = std::uint32_t{};
  if (not deserialiser.unpack(message.sequence) || not deserialiser.unpack(message.time) ||
      not deserialiser.unpack(count) || count > MAX_VALUES ||
      bytes.size_bytes() != HEADER_SIZE + (static_cast<std::size_t>(count) * sizeof(double))) {
    return false;
  }
  auto values = std::vector<double>(count);
  for (auto& value : values) {
    if (not deserialiser.unpack(value)) {
      return false;
    }
  }
  message.values = std::move(values);
  return true;
}

inline auto encode(const ControlMessage& message) -> std::expected<std::vector<std::byte>, std::string> {
  if (message.name.size() >= MAX_NAME_LENGTH) {
    return std::unexpected("Control parameter name is too long");
  }
  auto name = std::array<char, MAX_NAME_LENGTH>{};
  std::ranges::copy(message.name, name.begin());
  auto output = grape::serdes::OutStream<128>{};
  auto serialiser = grape::serdes::Serialiser(output);
  const auto command = static_cast<std::uint8_t>(message.command);
  if (not serialiser.pack(command) || not serialiser.pack(name) || not serialiser.pack(message.value)) {
    return std::unexpected("Unable to encode qmotor command");
  }
  const auto data = output.data();
  return std::vector<std::byte>(data.begin(), data.end());
}

inline auto decode(std::span<const std::byte> bytes, ControlMessage& message) -> bool {
  constexpr auto EXPECTED_SIZE = sizeof(std::uint8_t) + MAX_NAME_LENGTH + sizeof(double);
  if (bytes.size_bytes() != EXPECTED_SIZE) {
    return false;
  }
  auto input = grape::serdes::InStream(bytes);
  auto deserialiser = grape::serdes::Deserialiser(input);
  auto command = std::uint8_t{};
  auto name = std::array<char, MAX_NAME_LENGTH>{};
  if (not deserialiser.unpack(command) ||
      command > static_cast<std::uint8_t>(Command::SetDouble) ||
      not deserialiser.unpack(name) || not deserialiser.unpack(message.value)) {
    return false;
  }
  if (command == static_cast<std::uint8_t>(Command::SetDouble) &&
      not std::isfinite(message.value)) {
    return false;
  }
  const auto name_end = std::ranges::find(name, '\0');
  if (name_end == name.end() ||
      not std::ranges::all_of(std::span(name).subspan(static_cast<std::size_t>(name_end - name.begin())),
                              [](char ch) { return ch == '\0'; })) {
    return false;
  }
  message.command = static_cast<Command>(command);
  message.name.assign(name.begin(), name_end);
  return true;
}

template <typename T>
auto readNumber(std::span<const std::byte> bytes) -> double {
  T value{};
  if (bytes.size_bytes() < sizeof(T)) {
    return 0.0;
  }
  std::memcpy(&value, bytes.data(), sizeof(T));
  return static_cast<double>(value);
}

inline auto readNumber(grape::probe::TypeId type, std::span<const std::byte> bytes) -> double {
  using Type = grape::probe::TypeId;
  switch (type) {
    case Type::Int8: return readNumber<std::int8_t>(bytes);
    case Type::Uint8: return readNumber<std::uint8_t>(bytes);
    case Type::Int16: return readNumber<std::int16_t>(bytes);
    case Type::Uint16: return readNumber<std::uint16_t>(bytes);
    case Type::Int32: return readNumber<std::int32_t>(bytes);
    case Type::Uint32: return readNumber<std::uint32_t>(bytes);
    case Type::Int64: return readNumber<std::int64_t>(bytes);
    case Type::Uint64: return readNumber<std::uint64_t>(bytes);
    case Type::Float32: return readNumber<float>(bytes);
    case Type::Float64: return readNumber<double>(bytes);
  }
  return 0.0;
}

}  // namespace grape::qmotor::wire
