//=================================================================================================
// Copyright (C) 2025 GRAPE Contributors
//=================================================================================================

#pragma once

#include <expected>
#include <utility>

#include "grape/ipc/error.h"
#include "grape/ipc/raw_publisher.h"
#include "grape/ipc/topic.h"
#include "grape/serdes/serdes.h"
#include "grape/serdes/stream.h"

namespace grape::ipc {

//=================================================================================================
/// Publisher templated on topic attributes
///
template <TopicAttributes TopicAttr>
class Publisher : public RawPublisher {
public:
  explicit Publisher(const TopicAttr& topic_attr, MatchCallback&& match_cb = nullptr)
    : RawPublisher(toTopic(topic_attr), std::move(match_cb)) {
  }

  /// Serialise and publish data. Not thread-safe: use a publisher per thread.
  /// @return nothing on success, error on failure
  [[nodiscard]] auto publish(const TopicAttr::DataType& data) const -> std::expected<void, Error> {
    thread_local auto stream = serdes::OutStream<TopicAttr::SERDES_BUFFER_SIZE>{};
    stream.reset();
    if (not serdes::Serialiser(stream).pack(data)) {
      return std::unexpected{ Error::SerialisationFailed };
    }
    return RawPublisher::publish(stream.data());
  }
};

template <TopicAttributes TopicAttr>
Publisher(const TopicAttr&, MatchCallback&& = nullptr) -> Publisher<TopicAttr>;

}  // namespace grape::ipc
