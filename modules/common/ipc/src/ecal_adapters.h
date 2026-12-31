//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <utility>

#include <ecal/pubsub/types.h>
#include <ecal/types.h>

#include "grape/ipc/match.h"
#include "grape/ipc/topic.h"

namespace grape::ipc {

//-------------------------------------------------------------------------------------------------
inline auto toTypeInfo(const Topic& topic) -> eCAL::SDataTypeInformation {
  return { .name = topic.type_name, .encoding = "grape", .descriptor = "" };
}

//-------------------------------------------------------------------------------------------------
/// Adapts a match callback to an eCAL event callback
/// @param remote_type Member of the eCAL event that describes the data type of the remote endpoint
template <typename Event>
auto toEventCallback(MatchCallback&& match_cb, eCAL::SDataTypeInformation Event::* remote_type) {
  return [callback = std::move(match_cb), remote_type](const eCAL::STopicId& remote,
                                                       const Event& event) -> void {
    using Type = decltype(event.event_type);
    const auto is_matched = event.event_type == Type::connected;
    if (not callback || not(is_matched || event.event_type == Type::disconnected)) {
      return;
    }
    callback({
        .remote_entity = { .host = remote.topic_id.host_name, .id = remote.topic_id.entity_id },
        .status = is_matched ? Match::Status::Matched : Match::Status::Unmatched,
        .topic = { .name = remote.topic_name, .type_name = (event.*remote_type).name },
    });
  };
}

}  // namespace grape::ipc
