//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/ipc/discovery.h"

#include <set>
#include <tuple>

#include <ecal/pubsub/types.h>
#include <ecal/registration.h>
#include <ecal/types.h>

namespace grape::ipc {

//-------------------------------------------------------------------------------------------------
auto discover() -> std::unordered_map<TopicName, Endpoints> {
  using namespace eCAL::Registration;
  auto topics = std::unordered_map<TopicName, Endpoints>{};

  const auto collect = [&topics](auto get_ids, auto get_info, auto Endpoints::* endpoints) {
    // NOLINTBEGIN(misc-const-correctness): set by get_ids and get_info
    auto ids = std::set<eCAL::STopicId>{};
    std::ignore = get_ids(ids);
    for (const auto& id : ids) {
      auto type_info = eCAL::SDataTypeInformation{};
      std::ignore = get_info(id, type_info);
      // NOLINTEND(misc-const-correctness)
      (topics[id.topic_name].*endpoints)
          .push_back({
              .entity_id = { .host = id.topic_id.host_name, .id = id.topic_id.entity_id },
              .type_name = type_info.name,
              .encoding = type_info.encoding,
          });
    }
  };

  collect(GetPublisherIDs, GetPublisherInfo, &Endpoints::publishers);
  collect(GetSubscriberIDs, GetSubscriberInfo, &Endpoints::subscribers);
  return topics;
}

}  // namespace grape::ipc
