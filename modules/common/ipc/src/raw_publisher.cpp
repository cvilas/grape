//=================================================================================================
// Copyright (C) 2025 GRAPE Contributors
//=================================================================================================

#include "grape/ipc/raw_publisher.h"

#include <utility>

#include <ecal/pubsub/publisher.h>

#include "ecal_adapters.h"
#include "grape/exception.h"
#include "grape/ipc/session.h"
#include "grape/wall_clock.h"

namespace grape::ipc {

//=================================================================================================
struct RawPublisher::Impl {
  eCAL::CPublisher publisher;
};

//-------------------------------------------------------------------------------------------------
RawPublisher::RawPublisher(const Topic& topic, MatchCallback&& match_cb) {
  if (not ok()) {
    panic("Not initialised");
  }
  impl_ = std::make_unique<Impl>(eCAL::CPublisher(
      topic.name, toTypeInfo(topic),
      toEventCallback(std::move(match_cb), &eCAL::SPubEventCallbackData::subscriber_datatype)));
}

//-------------------------------------------------------------------------------------------------
RawPublisher::~RawPublisher() = default;

//-------------------------------------------------------------------------------------------------
RawPublisher::RawPublisher(RawPublisher&&) noexcept = default;

//-------------------------------------------------------------------------------------------------
auto RawPublisher::publish(std::span<const std::byte> bytes) const -> std::expected<void, Error> {
  if (not impl_->publisher.Send(bytes.data(), bytes.size(),
                                WallClock::toMicros(WallClock::now())) &&
      impl_->publisher.GetSubscriberCount() > 0U) {
    return std::unexpected{ Error::PublishFailed };
  }
  return {};
}

//-------------------------------------------------------------------------------------------------
auto RawPublisher::subscriberCount() const -> std::size_t {
  return impl_->publisher.GetSubscriberCount();
}

//-------------------------------------------------------------------------------------------------
auto RawPublisher::id() const -> std::uint64_t {
  return impl_->publisher.GetTopicId().topic_id.entity_id;
}

}  // namespace grape::ipc
