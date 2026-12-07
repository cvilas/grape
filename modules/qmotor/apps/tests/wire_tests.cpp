//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "catch2/catch_test_macros.hpp"
#include "../wire.h"

namespace {

TEST_CASE("qmotor IPC wire messages roundtrip", "[qmotor][wire]") {
  using namespace grape::qmotor::wire;

  auto metadata = Metadata{
    .program = "sine",
    .state = 2,
    .dropped_snapshots = 7,
    .signals = {
      { .name = "time",
        .type = grape::probe::TypeId::Float64,
        .role = grape::probe::Signal::Role::Timestamp,
        .elements = 1 },
      { .name = "wave",
        .type = grape::probe::TypeId::Float32,
        .role = grape::probe::Signal::Role::Watch,
        .elements = 2 },
    },
  };
  const auto metadata_bytes = encode(metadata);
  REQUIRE(metadata_bytes);
  auto decoded_metadata = Metadata{};
  REQUIRE(decode(*metadata_bytes, decoded_metadata));
  CHECK(decoded_metadata.program == metadata.program);
  CHECK(decoded_metadata.state == metadata.state);
  CHECK(decoded_metadata.dropped_snapshots == metadata.dropped_snapshots);
  REQUIRE(decoded_metadata.signals.size() == 2);
  CHECK(decoded_metadata.signals.at(1).name == "wave");
  CHECK(decoded_metadata.signals.at(1).elements == 2);

  const auto snapshot = Snapshot{ .sequence = 44, .time = 1.25, .values = { 1.25, -2.0, 3.5 } };
  const auto snapshot_bytes = encode(snapshot);
  REQUIRE(snapshot_bytes);
  auto decoded_snapshot = Snapshot{};
  REQUIRE(decode(*snapshot_bytes, decoded_snapshot));
  CHECK(decoded_snapshot.sequence == snapshot.sequence);
  CHECK(decoded_snapshot.time == snapshot.time);
  CHECK(decoded_snapshot.values == snapshot.values);

  const auto command = ControlMessage{
    .command = Command::SetDouble,
    .name = "amplitude",
    .value = 2.5,
  };
  const auto command_bytes = encode(command);
  REQUIRE(command_bytes);
  auto decoded_command = ControlMessage{};
  REQUIRE(decode(*command_bytes, decoded_command));
  CHECK(decoded_command.command == command.command);
  CHECK(decoded_command.name == command.name);
  CHECK(decoded_command.value == command.value);
}

TEST_CASE("qmotor IPC decoder rejects malformed and oversized frames", "[qmotor][wire]") {
  using namespace grape::qmotor::wire;

  auto snapshot = Snapshot{};
  const auto truncated = std::array<std::byte, 3>{};
  CHECK(not decode(truncated, snapshot));

  auto command = ControlMessage{};
  auto invalid_command = std::array<std::byte, sizeof(std::uint8_t) + MAX_NAME_LENGTH +
                                                    sizeof(double)>{};
  invalid_command.at(0) = std::byte{ 0xff };
  CHECK(not decode(invalid_command, command));

  auto metadata = Metadata{};
  const auto oversized = std::vector<std::byte>(MAX_WIRE_BYTES + 1);
  CHECK(not decode(oversized, metadata));
}

}  // namespace
