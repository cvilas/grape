//=================================================================================================
// Copyright (C) 2023 GRAPE Contributors
//=================================================================================================

#include <cstdlib>

#include "grape/exception.h"

namespace {
[[noreturn]] void functionThatThrows() {
  grape::panic("Boom!!");
}

[[noreturn]] void doWork() {
  functionThatThrows();
}
}  // namespace

//=================================================================================================
/// Demonstrates usage and handling of exceptions
auto main() -> int {
  try {
    doWork();
    return EXIT_SUCCESS;
  } catch (...) {
    grape::Exception::print();
    return EXIT_FAILURE;
  }
}
