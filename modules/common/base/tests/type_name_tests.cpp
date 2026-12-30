//=================================================================================================
// Copyright (C) 2023 GRAPE Contributors
//=================================================================================================

// Compile-time tests: a failure breaks the build

#include "grape/type_name.h"

namespace my_ns {
template <typename T>
struct CustomType {};  // NOLINT(misc-use-internal-linkage)
}  // namespace my_ns

namespace {

static_assert(grape::getTypeName<int>() == "int");
static_assert(grape::getTypeName<my_ns::CustomType<int>>() == "my_ns::CustomType<int>");

}  // namespace
