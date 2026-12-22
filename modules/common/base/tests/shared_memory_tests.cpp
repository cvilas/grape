//=================================================================================================
// Copyright (C) 2025 GRAPE Contributors
//=================================================================================================

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <random>
#include <thread>

#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "catch2/catch_test_macros.hpp"
#include "grape/shared_memory.h"
#include "grape/utils/scope_guard.h"

namespace {

using ShMem = grape::SharedMemory;

constexpr auto TEST_SHM_SIZE = 1024U;

//-------------------------------------------------------------------------------------------------
auto createUniqueShmName() -> std::string {
  static auto counter = std::atomic_int{ 0 };
  return "/test_shm_" + std::to_string(counter++);
}

//-------------------------------------------------------------------------------------------------
auto createRandomData() -> std::array<std::byte, TEST_SHM_SIZE> {
  std::random_device rd;
  std::mt19937 gen(rd());
  const auto range = std::pair<int, int>{ 0, 0xFF };
  std::uniform_int_distribution<int> dist(range.first, range.second);

  std::array<std::byte, TEST_SHM_SIZE> data{};
  std::ranges::generate(data, [&dist, &gen] noexcept { return std::byte(dist(gen)); });
  return data;
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Basic creation and existence checks", "[SharedMemory]") {
  // Creating an shm with invalid name fails
  const auto* const invalid_shm_name = "/invalid/name/format";
  REQUIRE_FALSE(ShMem::create(invalid_shm_name, TEST_SHM_SIZE, ShMem::Access::ReadWrite));

  const auto test_shm_name = createUniqueShmName();

  // shouldn't exist yet
  REQUIRE_FALSE(ShMem::exists(test_shm_name));
  REQUIRE_FALSE(ShMem::remove(test_shm_name));

  // opening a non-existent shared memory fails
  REQUIRE_FALSE(ShMem::open(test_shm_name, ShMem::Access::ReadOnly));

  // create, then check
  auto maybe_shm = ShMem::create(test_shm_name, TEST_SHM_SIZE, ShMem::Access::ReadWrite);
  REQUIRE(ShMem::exists(test_shm_name));

  // Check requested data size
  REQUIRE(maybe_shm.has_value());
  REQUIRE(maybe_shm->data().size() == TEST_SHM_SIZE);

  // Creating shared memory that already exists should fail
  REQUIRE_FALSE(ShMem::create(test_shm_name, TEST_SHM_SIZE, ShMem::Access::ReadWrite));

  // Opening an existing shared memory object should succeed
  auto maybe_shm_open = ShMem::open(test_shm_name, ShMem::Access::ReadOnly);
  REQUIRE(maybe_shm_open.has_value());

  // Opened shared memory segment should have the expected size
  REQUIRE(maybe_shm_open->data().size() == TEST_SHM_SIZE);

  REQUIRE(ShMem::remove(test_shm_name));
  REQUIRE_FALSE(ShMem::exists(test_shm_name));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Basic write and read", "[SharedMemory]") {
  const auto test_shm_name = createUniqueShmName();
  const auto test_data = createRandomData();

  {  // create shm and write test data
    const auto shm_size = test_data.size();
    auto shm_opt = ShMem::create(test_shm_name, shm_size, ShMem::Access::ReadWrite);
    REQUIRE(shm_opt.has_value());
    auto& shm = shm_opt.value();
    std::ranges::copy(test_data, std::begin(shm.data()));
    shm.close();
  }
  {  // open the shared memory, read it and confirm data is as expected
    auto shm_opt = ShMem::open(test_shm_name, ShMem::Access::ReadOnly);
    REQUIRE(shm_opt.has_value());
    auto& shm = shm_opt.value();
    REQUIRE(std::ranges::equal(shm.data(), test_data));
    shm.close();

    // Data span should be empty after close
    REQUIRE(shm.data().empty());
    REQUIRE(shm.data().data() == nullptr);
  }

  std::ignore = ShMem::remove(test_shm_name);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Failed creation removes the shared memory object", "[SharedMemory]") {
  const auto test_shm_name = createUniqueShmName();

  const auto maybe_shm = ShMem::create(test_shm_name, 0, ShMem::Access::ReadWrite);

  REQUIRE_FALSE(maybe_shm);
  REQUIRE_FALSE(ShMem::exists(test_shm_name));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A region has one owner until it closes", "[SharedMemory]") {
  const auto test_shm_name = createUniqueShmName();
  const auto cleanup = grape::ScopeGuard{ [&test_shm_name] {
    std::ignore = ShMem::remove(test_shm_name);  // also when a check fails
  } };
  REQUIRE_FALSE(ShMem::own(test_shm_name, ShMem::IfAbsent::Fail));

  auto owner = ShMem::own(test_shm_name, ShMem::IfAbsent::Create);
  REQUIRE(owner.has_value());
  REQUIRE(owner->data().empty());
  REQUIRE_FALSE(ShMem::open(test_shm_name, ShMem::Access::ReadOnly));  // not until sized
  REQUIRE(owner->allocate(TEST_SHM_SIZE));
  REQUIRE(owner->data().size_bytes() == TEST_SHM_SIZE);
  REQUIRE_FALSE(owner->allocate(TEST_SHM_SIZE));  // sized once

  const auto observer = ShMem::open(test_shm_name, ShMem::Access::ReadOnly);
  REQUIRE(observer.has_value());
  REQUIRE(observer->isLocked());     // read-only regions can see the owner
  REQUIRE_FALSE(owner->isLocked());  // a region's own lock does not count
  REQUIRE_FALSE(ShMem::own(test_shm_name, ShMem::IfAbsent::Create));

  owner->close();  // as when the owning process exits
  REQUIRE_FALSE(observer->isLocked());
  auto next = ShMem::own(test_shm_name, ShMem::IfAbsent::Fail);
  REQUIRE(next.has_value());
  REQUIRE(next->data().size_bytes() == TEST_SHM_SIZE);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A region sized but not mapped cannot be sized again", "[SharedMemory]") {
  // As after allocate() sized the object and then failed to map it: sizing it again could shrink
  // it under another process's mapping
  const auto test_shm_name = createUniqueShmName();
  const auto cleanup = grape::ScopeGuard{ [&test_shm_name] {
    std::ignore = ShMem::remove(test_shm_name);  // also when a check fails
  } };
  auto owner = ShMem::own(test_shm_name, ShMem::IfAbsent::Create);
  REQUIRE(owner.has_value());
  REQUIRE(owner->data().empty());
  const auto fd = ::shm_open(test_shm_name.c_str(), O_RDWR, 0);
  REQUIRE(fd >= 0);
  REQUIRE(::ftruncate(fd, TEST_SHM_SIZE) == 0);
  ::close(fd);

  REQUIRE_FALSE(owner->allocate(TEST_SHM_SIZE / 2));
  const auto observer = ShMem::open(test_shm_name, ShMem::Access::ReadOnly);
  REQUIRE(observer.has_value());
  REQUIRE(observer->data().size_bytes() == TEST_SHM_SIZE);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("An owner unlinks its own region only", "[SharedMemory]") {
  const auto test_shm_name = createUniqueShmName();
  const auto cleanup = grape::ScopeGuard{ [&test_shm_name] {
    std::ignore = ShMem::remove(test_shm_name);  // also when a check fails
  } };
  auto first = ShMem::own(test_shm_name, ShMem::IfAbsent::Create);
  REQUIRE(first.has_value());
  REQUIRE(first->unlink());
  REQUIRE_FALSE(ShMem::exists(test_shm_name));

  // The name goes to another region, while the first is still open and locked
  auto second = ShMem::own(test_shm_name, ShMem::IfAbsent::Create);
  REQUIRE(second.has_value());
  REQUIRE_FALSE(first->unlink());  // must not remove the second
  REQUIRE(ShMem::exists(test_shm_name));

  // Regions opened, not owned, cannot unlink or allocate
  REQUIRE(second->allocate(TEST_SHM_SIZE));
  auto opened = ShMem::open(test_shm_name, ShMem::Access::ReadWrite);
  REQUIRE(opened.has_value());
  REQUIRE_FALSE(opened->unlink());
  REQUIRE(ShMem::exists(test_shm_name));

  REQUIRE(second->unlink());
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("SharedMemory move semantics", "[SharedMemory]") {
  SECTION("Move constructor works correctly") {
    const auto test_shm_name = createUniqueShmName();
    auto maybe_shm = ShMem::create(test_shm_name, TEST_SHM_SIZE, ShMem::Access::ReadWrite);
    REQUIRE(maybe_shm.has_value());

    const auto original_data = maybe_shm->data();
    REQUIRE_FALSE(original_data.empty());

    // Move construct
    auto moved_shm = std::move(maybe_shm.value());

    // Original should be empty, moved should have the data
    REQUIRE(maybe_shm->data().empty());
    REQUIRE(moved_shm.data().data() == original_data.data());
    REQUIRE(moved_shm.data().size() == original_data.size());

    moved_shm.close();
    std::ignore = ShMem::remove(test_shm_name);
  }

  SECTION("Move assignment works correctly") {
    const auto test_shm_name = createUniqueShmName();
    const auto test_shm_name2 = createUniqueShmName();
    auto result1 = ShMem::create(test_shm_name, TEST_SHM_SIZE, ShMem::Access::ReadWrite);
    auto result2 = ShMem::create(test_shm_name2, TEST_SHM_SIZE * 2UZ, ShMem::Access::ReadWrite);
    REQUIRE(result1.has_value());
    REQUIRE(result2.has_value());

    const auto original_data2 = result2->data();

    // Move assign
    result1.value() = std::move(result2.value());

    // result1 should now have result2's data, result2 should be empty
    REQUIRE(result2->data().empty());
    REQUIRE(result1->data().data() == original_data2.data());
    REQUIRE(result1->data().size() == original_data2.size());

    result1->close();
    std::ignore = ShMem::remove(test_shm_name);
    std::ignore = ShMem::remove(test_shm_name2);
  }
}

}  // namespace
