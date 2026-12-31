//=================================================================================================
// Copyright (C) 2025 GRAPE Contributors
//=================================================================================================

#include "grape/ipc/raw_subscriber.h"

#include <utility>

#include <ecal/config.h>
#include <ecal/pubsub/subscriber.h>

#include "ecal_adapters.h"
#include "grape/exception.h"
#include "grape/ipc/qos.h"
#include "grape/ipc/session.h"

namespace grape::ipc {

//=================================================================================================
struct RawSubscriber::Impl {
  eCAL::CSubscriber subscriber;
};

//-------------------------------------------------------------------------------------------------
RawSubscriber::RawSubscriber(const Topic& topic, QoS qos, DataCallback&& data_cb,
                             MatchCallback&& match_cb) {
  if (not ok()) {
    panic("Not initialised");
  }
  auto config = eCAL::GetSubscriberConfiguration();
  config.layer.udp.enable = (qos == QoS::BestEffort);
  config.layer.tcp.enable = (qos == QoS::Reliable);
  impl_ = std::make_unique<Impl>(eCAL::CSubscriber(
      topic.name, toTypeInfo(topic),
      toEventCallback(std::move(match_cb), &eCAL::SSubEventCallbackData::publisher_datatype),
      config));
  if (not data_cb) {
    return;
  }
  impl_->subscriber.SetReceiveCallback(
      [callback = std::move(data_cb)](const eCAL::STopicId& publisher,
                                      const eCAL::SDataTypeInformation& type_info,
                                      const eCAL::SReceiveCallbackData& sample) -> void {
        callback({
            .data = { static_cast<const std::byte*>(sample.buffer), sample.buffer_size },
            .info = { .publish_time = WallClock::fromMicros(sample.send_timestamp),
                      .publisher = { .host = publisher.topic_id.host_name,
                                     .id = publisher.topic_id.entity_id, },
                      .type_name = type_info.name, },
        });
      });
}

//-------------------------------------------------------------------------------------------------
RawSubscriber::RawSubscriber(const std::string& topic_name, QoS qos, DataCallback&& data_cb,
                             MatchCallback&& match_cb)
  : RawSubscriber(Topic{ .name = topic_name }, qos, std::move(data_cb), std::move(match_cb)) {
}

//-------------------------------------------------------------------------------------------------
RawSubscriber::~RawSubscriber() {
  if (impl_ != nullptr) {
    impl_->subscriber.RemoveReceiveCallback();  // waits for a callback in progress
  }
}

//-------------------------------------------------------------------------------------------------
RawSubscriber::RawSubscriber(RawSubscriber&&) noexcept = default;

//-------------------------------------------------------------------------------------------------
auto RawSubscriber::publisherCount() const -> std::size_t {
  return impl_->subscriber.GetPublisherCount();
}

//-------------------------------------------------------------------------------------------------
auto RawSubscriber::id() const -> std::uint64_t {
  return impl_->subscriber.GetTopicId().topic_id.entity_id;
}

}  // namespace grape::ipc
