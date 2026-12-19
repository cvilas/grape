//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <format>
#include <set>
#include <string>

#include <ecal/registration.h>

#include "grape/ipc/match.h"

//=================================================================================================
// Reports for when a pub-sub test sees an unexpected number of endpoints. A subscriber counts each
// distinct (entity id, host, process id) it has registered for its topic: these show whether extra
// counts are other publishers on the topic, or one publisher counted twice.
namespace grape::ipc::test {

//-------------------------------------------------------------------------------------------------
/// Records the match events an endpoint receives, from any thread, without locking. Two "Matched"
/// events from one entity mean it was counted twice.
class MatchLog {
public:
  void record(const Match& match) {
    const auto index = count_.fetch_add(1);
    if (index < CAPACITY) {
      events_.at(index).store(Event{ .id = match.remote_entity.id, .status = match.status });
    }
  }

  [[nodiscard]] auto str() const -> std::string {
    const auto count = count_.load();
    auto out = std::string{};
    for (auto i = 0UZ; i < std::min(count, CAPACITY); ++i) {
      const auto event = events_.at(i).load();
      out += std::format("\n  {} {:#x}", toString(event.status), event.id);
    }
    if (count > CAPACITY) {
      out += std::format("\n  ... and {} more", count - CAPACITY);
    }
    return out.empty() ? " (none)" : out;
  }

private:
  struct Event {
    std::uint64_t id{};
    Match::Status status{};
  };
  static constexpr auto CAPACITY = 16UZ;
  std::array<std::atomic<Event>, CAPACITY> events_{};
  std::atomic_size_t count_{ 0 };
};

//-------------------------------------------------------------------------------------------------
/// @return The publishers eCAL has registered on a topic, with their host and process
[[nodiscard]] inline auto registeredPublishers(const std::string& topic_name) -> std::string {
  auto ids = std::set<eCAL::STopicId>{};
  if (not eCAL::Registration::GetPublisherIDs(ids)) {
    return " (registration query failed)";
  }
  auto out = std::string{};
  for (const auto& id : ids) {
    if (id.topic_name == topic_name) {
      out += std::format("\n  {}:{:#x} (process {})", id.topic_id.host_name,
                         id.topic_id.entity_id, id.topic_id.process_id);
    }
  }
  return out.empty() ? " (none)" : out;
}

}  // namespace grape::ipc::test
