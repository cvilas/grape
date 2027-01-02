//=================================================================================================
// Copyright (C) 2027 GRAPE Contributors
//=================================================================================================

#pragma once

#include <string>

#include "grape/ipc/qos.h"
#include "grape/linalg/serdes.h"  // IWYU pragma: keep: serialises the members of Estimate
#include "grape/nav_interface/types.h"
#include "grape/wall_clock.h"

namespace grape::nav_link {

//=================================================================================================
/// Attributes of the IPC topic that carries state estimates (see grape/ipc/topic.h)
struct EstimateTopic {
  using DataType = nav_interface::Estimate;

  /// Over Wi-Fi, best-effort messages are multicast: 5% were lost, and the access point held the
  /// others for up to 100 ms. Reliable ones took a few ms, and none were lost.
  static constexpr auto QOS = ipc::QoS::Reliable;

  static constexpr auto SERDES_BUFFER_SIZE = 256U;
  static constexpr auto DEFAULT_NAME = "/nav_estimate";

  std::string name{ DEFAULT_NAME };

  [[nodiscard]] auto topicName() const -> std::string {
    return name;
  }
};

//-------------------------------------------------------------------------------------------------
/// Puts an estimate from another host on this host's monotonic clock. As accurate as the two hosts'
/// clocks are synchronised, such as with NTP or PTP.
/// @param utc_time Estimate::utc_time
/// @param utc_now Time now on this host
/// @param now The same on its monotonic clock
/// @return Estimate::time on this host
[[nodiscard]] constexpr auto toLocalTime(WallClock::TimePoint utc_time,
                                         WallClock::TimePoint utc_now, nav_interface::Timestamp now)
    -> nav_interface::Timestamp {
  return now - (utc_now - utc_time);
}

}  // namespace grape::nav_link
