//=================================================================================================
// Copyright (C) 2023 GRAPE Contributors
//=================================================================================================

#include <string>

#include "catch2/catch_test_macros.hpp"
#include "grape/ipc2/ip.h"

namespace {

using grape::ipc2::IPAddress;

//-------------------------------------------------------------------------------------------------
TEST_CASE("IP addresses convert from and to strings", "[ipc2]") {
  using Version = IPAddress::Version;

  const auto ipv4 = IPAddress::fromString("192.168.1.2").value_or(IPAddress{});
  CHECK(ipv4.version == Version::IPv4);
  CHECK(ipv4.bytes == decltype(ipv4.bytes){ 192, 168, 1, 2 });
  CHECK(toString(ipv4) == "192.168.1.2");

  for (const auto* const str : { "2001:db8::1234:5678", "::1", "::ffff:192.168.0.1" }) {
    const auto ipv6 = IPAddress::fromString(str).value_or(IPAddress{});
    CHECK(ipv6.version == Version::IPv6);
    CHECK(toString(ipv6) == str);
  }

  for (const auto* const str : { "", "256.1.2.3", "1.2.3", "a.b.c.d", "2001::1::2", "::gggg" }) {
    CHECK_FALSE(IPAddress::fromString(str).has_value());
  }
}

}  // namespace
