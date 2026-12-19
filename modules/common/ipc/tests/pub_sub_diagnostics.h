//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <format>
#include <set>
#include <string>

#include <ecal/registration.h>

#include "grape/ipc/entity_id.h"
#include "grape/ipc/match.h"

//=================================================================================================
// Reports for when a pub-sub test sees an unexpected number of endpoints. A subscriber counts each
// distinct (entity id, host, process id) it has registered for its topic: these show whether extra
// counts are other publishers on the topic, or one publisher counted twice.
namespace grape::ipc::test {

//-------------------------------------------------------------------------------------------------
/// Records the match events an endpoint receives, from any thread, without locking. Two "Matched"
/// events from one entity (host and id) mean it was counted twice.
class MatchLog {
public:
  void record(const Match& match) {
    const auto index = count_.fetch_add(1, std::memory_order_relaxed);
    if (index >= CAPACITY) {
      return;
    }
    // The slot is this call's alone until its status is stored: plain writes, published by it
    auto& slot = slots_.at(index);
    const auto& host = match.remote_entity.host;
    slot.host_length = std::min(host.size(), slot.host.size());
    std::ranges::copy_n(host.begin(), static_cast<std::ptrdiff_t>(slot.host_length),
                        slot.host.begin());
    slot.id = match.remote_entity.id;
    slot.status.store(static_cast<std::uint8_t>(match.status) + 1U, std::memory_order_release);
  }

  [[nodiscard]] auto str() const -> std::string {
    const auto count = count_.load(std::memory_order_relaxed);
    auto out = std::string{};
    for (auto i = 0UZ; i < std::min(count, CAPACITY); ++i) {
      const auto& slot = slots_.at(i);
      const auto status = slot.status.load(std::memory_order_acquire);
      if (status == PENDING) {
        out += "\n  (event being recorded)";
        continue;
      }
      const auto entity = EntityId{ .host = std::string{ slot.host.data(), slot.host_length },
                                    .id = slot.id, };
      out += std::format("\n  {} {}", toString(static_cast<Match::Status>(status - 1U)),
                         toString(entity));
    }
    if (count > CAPACITY) {
      out += std::format("\n  ... and {} more", count - CAPACITY);
    }
    return out.empty() ? " (none)" : out;
  }

private:
  static constexpr auto CAPACITY = 16UZ;
  static constexpr auto HOST_CAPACITY = 64UZ;  //!< Longer host names are truncated
  static constexpr auto PENDING = std::uint8_t{ 0 };  //!< status is stored as Match::Status + 1
  struct Slot {
    std::array<char, HOST_CAPACITY> host{};
    std::size_t host_length{ 0 };
    std::uint64_t id{ 0 };
    std::atomic_uint8_t status{ PENDING };
  };
  static_assert(std::atomic_uint8_t::is_always_lock_free);
  static_assert(std::atomic_size_t::is_always_lock_free);
  std::array<Slot, CAPACITY> slots_{};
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
