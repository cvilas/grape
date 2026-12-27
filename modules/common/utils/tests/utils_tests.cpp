//=================================================================================================
// Copyright (C) 2023 GRAPE Contributors
//=================================================================================================

// Compile-time tests: a failure breaks the build

#include "grape/utils/utils.h"

namespace my_ns {
template <typename T>
struct CustomType {};  // NOLINT(misc-use-internal-linkage)
}  // namespace my_ns

namespace {

static_assert(grape::utils::truncate("/path/to/some/file.txt", "to", ".txt") == "to/some/file");
static_assert(grape::utils::getTypeName<int>() == "int");
static_assert(grape::utils::getTypeName<my_ns::CustomType<int>>() == "my_ns::CustomType<int>");

}  // namespace
