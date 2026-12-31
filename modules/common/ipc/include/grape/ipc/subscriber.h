//=================================================================================================
// Copyright (C) 2025 GRAPE Contributors
//=================================================================================================

#pragma once

#include <expected>
#include <functional>
#include <utility>

#include "grape/ipc/error.h"
#include "grape/ipc/raw_subscriber.h"
#include "grape/ipc/topic.h"
#include "grape/serdes/serdes.h"
#include "grape/serdes/stream.h"

namespace grape::ipc {

//=================================================================================================
/// Subscriber templated in topic attributes
///
template <TopicAttributes TopicAttr>
class Subscriber : public RawSubscriber {
public:
  using DataCallback = std::function<void(const std::expected<typename TopicAttr::DataType, Error>&,
                                          const SampleInfo&)>;

  Subscriber(const TopicAttr& topic_attr, DataCallback&& data_cb,
             MatchCallback&& match_cb = nullptr)
    : RawSubscriber(
          toTopic(topic_attr), TopicAttr::QOS,
          [callback = std::move(data_cb)](const Sample& sample) {
            if (not callback) {
              return;
            }
            auto data = std::expected<typename TopicAttr::DataType, Error>{};
            auto stream = serdes::InStream(sample.data);
            if (not serdes::Deserialiser(stream).unpack(*data)) {
              data = std::unexpected{ Error::DeserialisationFailed };
            }
            callback(data, sample.info);
          },
          std::move(match_cb)) {
  }
};

template <TopicAttributes TopicAttr>
Subscriber(const TopicAttr&, typename Subscriber<TopicAttr>::DataCallback&&,
           MatchCallback&& = nullptr) -> Subscriber<TopicAttr>;

}  // namespace grape::ipc
