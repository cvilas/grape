//=================================================================================================
// Copyright (C) 2023 GRAPE Contributors
//=================================================================================================

#include <cstdlib>
#include <print>
#include <string>
#include <string_view>

#include "grape/exception.h"
#include "grape/script/script.h"

//=================================================================================================
// Example shows how to configure fields in a custom data structure from a script
//=================================================================================================

namespace {
// An example data structure that is constructed from configuration
struct PersonnelRecord {
  static auto fromConfig(const grape::script::ConfigTable& table) -> PersonnelRecord;
  unsigned int age{ 0 };
  std::string name;
};
}  // namespace

// example configuration script for PersonnelRecord (standard Lua script)
static constexpr std::string_view CONFIG = R"(
  name="Jane Smith"
  age=65
)";

//=================================================================================================
auto main(int argc, const char* argv[]) -> int {
  (void)argc;
  (void)argv;
  try {
    const auto script = grape::script::ConfigScript(std::string(CONFIG));
    const auto record = PersonnelRecord::fromConfig(script.table());
    std::println("From configuration, name='{}', age={}.", record.name, record.age);
    return EXIT_SUCCESS;
  } catch (...) {
    grape::Exception::print();
    return EXIT_FAILURE;
  }
}

//-------------------------------------------------------------------------------------------------
auto PersonnelRecord::fromConfig(const grape::script::ConfigTable& table) -> PersonnelRecord {
  return {
    .age = static_cast<unsigned int>(table.readOrThrow<int>("age")),
    .name = table.readOrThrow<std::string>("name"),
  };
}
