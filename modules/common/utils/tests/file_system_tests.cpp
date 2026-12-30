//=================================================================================================
// Copyright (C) 2023 GRAPE Contributors
//=================================================================================================

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>

#include <unistd.h>

#include "catch2/catch_test_macros.hpp"
#include "grape/utils/file_system.h"

namespace {

//-------------------------------------------------------------------------------------------------
// Runs in a new process, as the name is cached. An empty system_name counts as not set.
auto showSystemName(const std::filesystem::path& home, const std::string& system_name)
    -> std::string {
  const auto program = grape::utils::getProgramPath().parent_path() / "grape_show_system_name";
  const auto command =
      std::format("HOME='{}' SYSTEM_NAME='{}' '{}'", home.string(), system_name, program.string());
  // NOLINTNEXTLINE(bugprone-command-processor,cert-env33-c)
  auto* const output = popen(command.c_str(), "r");
  REQUIRE(output != nullptr);
  auto name = std::string{};
  for (auto next = std::fgetc(output); next != EOF and next != '\n'; next = std::fgetc(output)) {
    name += static_cast<char>(next);
  }
  CHECK(pclose(output) == 0);
  return name;
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Resolves file path in the right order", "[file_system]") {
  namespace fs = std::filesystem;
  const auto file_name = "grape_utils_test_" + std::to_string(getpid());
  const auto home = fs::temp_directory_path() / (file_name + "_home");
  const auto user_file = home / ".grape" / file_name;
  const auto local_file = fs::current_path() / file_name;
  fs::create_directories(user_file.parent_path());
  std::ofstream{ user_file }.close();
  std::ofstream{ local_file }.close();

  // Must precede the first use of the search paths, as they are cached
  REQUIRE(setenv("HOME", home.c_str(), 1) == 0);  // NOLINT(concurrency-mt-unsafe)
  CHECK(grape::utils::getUserHomePath() == home);

  CHECK(grape::utils::resolveFilePath(file_name) == local_file);
  fs::remove(local_file);
  CHECK(grape::utils::resolveFilePath(file_name) == user_file);

  // A directory that can't be read is skipped
  fs::permissions(user_file.parent_path(), fs::perms::none);
  CHECK_NOTHROW(grape::utils::resolveFilePath(file_name));
  fs::permissions(user_file.parent_path(), fs::perms::owner_all);

  fs::remove_all(home);
  CHECK_FALSE(grape::utils::resolveFilePath(file_name).has_value());
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Resolves system name in the right order", "[file_system]") {
  namespace fs = std::filesystem;
  const auto home = fs::temp_directory_path() / std::format("grape_utils_test_{}", getpid());
  fs::create_directories(home / ".grape");
  CHECK(showSystemName(home, "") == grape::utils::getHostName());
  std::ofstream{ home / ".grape" / "system_name" } << "from_file\n";
  CHECK(showSystemName(home, "") == "from_file");
  CHECK(showSystemName(home, "from_env") == "from_env");
  fs::remove_all(home);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Identifies the host and program", "[file_system]") {
  CHECK_FALSE(grape::utils::getHostName().empty());
  CHECK(grape::utils::getProgramName() == "grape_utils_tests");
  CHECK(grape::utils::getProgramPath().is_absolute());
}

}  // namespace
