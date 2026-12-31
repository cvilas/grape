//=================================================================================================
// Copyright (C) 2025 GRAPE Contributors
//=================================================================================================

#pragma once

#include <cstddef>  // for byte, size_t
#include <cstdint>  // for uint64_t
#include <functional>
#include <memory>
#include <span>
#include <string>

#include "grape/ipc/entity_id.h"
#include "grape/ipc/match.h"
#include "grape/wall_clock.h"

namespace grape::ipc {

enum class QoS : std::uint8_t;
struct Topic;

//=================================================================================================
/// Meta information about data contained in a sample
struct SampleInfo {
  WallClock::TimePoint publish_time;
  EntityId publisher;
  std::string type_name;
};

//=================================================================================================
/// Defines data sample received by the subscriber, with related meta-information
struct Sample {
  std::span<const std::byte> data;
  SampleInfo info;
};

//=================================================================================================
/// Subscribers receive topic data. Callbacks run on background threads
///
class RawSubscriber {
public:
  /// Function signature for callback on received data
  using DataCallback = std::function<void(const Sample&)>;

  /// creates a subscriber
  /// @param topic Topic on which to listen to for data from matched publishers
  /// @param qos Quality of service desired on this topic
  /// @param data_cb Data processing callback, triggered on every newly received data sample
  /// @param match_cb Match callback, triggered when matched/unmatched with a remote publisher
  RawSubscriber(const Topic& topic, QoS qos, DataCallback&& data_cb,
                MatchCallback&& match_cb = nullptr);

  /// Creates a subscriber with only topic name specified. Data callback must handle types
  /// @param topic_name Name of the topic on which to listen to for data from matched publishers
  /// @param qos Quality of service desired on this topic
  /// @param data_cb Data processing callback, triggered on every newly received data sample
  /// @param match_cb Match callback, triggered when matched/unmatched with a remote publisher
  RawSubscriber(const std::string& topic_name, QoS qos, DataCallback&& data_cb,
                MatchCallback&& match_cb = nullptr);

  /// @return The number of publishers currently matched to this subscriber
  [[nodiscard]] auto publisherCount() const -> std::size_t;

  /// @return Unique identifier for this endpoint on the network
  [[nodiscard]] auto id() const -> std::uint64_t;

  virtual ~RawSubscriber();
  RawSubscriber(RawSubscriber&&) noexcept;
  RawSubscriber(const RawSubscriber&) = delete;
  auto operator=(const RawSubscriber&) = delete;
  auto operator=(RawSubscriber&&) noexcept = delete;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace grape::ipc
