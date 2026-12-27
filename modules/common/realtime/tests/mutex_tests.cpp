//=================================================================================================
// Copyright (C) 2023 GRAPE Contributors
//=================================================================================================

#include "catch2/catch_test_macros.hpp"
#include "grape/realtime/mutex.h"

namespace {

TEST_CASE("Mutex excludes further locking while held", "[Mutex]") {
  grape::realtime::Mutex mutex;
  REQUIRE(mutex.try_lock());
  REQUIRE_FALSE(mutex.try_lock());
  mutex.unlock();
  REQUIRE(mutex.try_lock());
  mutex.unlock();
}

}  // namespace
