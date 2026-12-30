//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

// Run with --help by ctest: parse() must print help and exit successfully, even though a required
// option is missing.

#include <cstdlib>
#include <tuple>

#include "grape/conio/program_options.h"
#include "grape/exception.h"

auto main(int argc, const char* argv[]) -> int {
  try {
    std::ignore = grape::conio::ProgramDescription("Help probe")
                      .declareOption<int>("required_key", "A required key")
                      .parse(argc, argv);
  } catch (...) {
    grape::Exception::print();
  }
  return EXIT_FAILURE;
}
