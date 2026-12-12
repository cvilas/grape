//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <cstddef>

namespace {

[[gnu::noinline]] auto violation(std::size_t size) noexcept [[clang::nonblocking]] -> void {
  auto* value = new std::byte[size];
  value[0] = std::byte{ 42 };
  delete[] value;
}

}  // namespace

auto main() -> int {
  violation(1);
  return 0;
}
