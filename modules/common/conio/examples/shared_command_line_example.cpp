//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

// Parsing a command line shared by several parsers. Try:
// grape_conio_shared_command_line_example --fps=60 --name=rover -- --fps=1 extra

#include <cstdlib>
#include <print>
#include <string>

#include "grape/conio/program_options.h"
#include "grape/exception.h"

namespace {

// A component that knows only its own options, and leaves the rest for others
auto parseCameraOptions(int argc, const char* const* argv) -> grape::conio::ProgramOptions {
  return grape::conio::ProgramDescription("Camera component")
      .declareOption<int>("fps", "Frame rate", 30)  // NOLINT(cppcoreguidelines-avoid-magic-numbers)
      .parseKnown(argc, argv);
}

}  // namespace

//=================================================================================================
auto main(int argc, const char* argv[]) -> int {
  try {
    const auto camera = parseCameraOptions(argc, argv);

    // The application parses what remains strictly, so a misspelt option is still caught.
    const auto rest = camera.rest();
    const auto app = grape::conio::ProgramDescription("Application")
                         .declareOption<std::string>("name", "System name", "demo")
                         .parse(static_cast<int>(rest.size()), rest.data());

    std::println("fps: {}", camera.get<int>("fps"));
    std::println("name: {}", app.get<std::string>("name"));
    std::println("after '--', passed on unparsed: {}", app.rest().subspan(1));
    return EXIT_SUCCESS;
  } catch (...) {
    grape::Exception::print();
    return EXIT_FAILURE;
  }
}
