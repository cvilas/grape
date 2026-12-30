//=================================================================================================
// Copyright (C) 2025 GRAPE Contributors
//=================================================================================================

#include "grape/utils/file_system.h"

#include <array>
#include <cstdlib>  // for getenv
#include <fstream>
#include <system_error>
#include <tuple>  // for ignore

#ifdef __APPLE__
#include <climits>  // for PATH_MAX
#include <cstdint>

#include <mach-o/dyld.h>
#endif

#include <pwd.h>     // for getpwuid, passwd
#include <unistd.h>  // for gethostname, getuid

namespace {

//-------------------------------------------------------------------------------------------------
auto readProgramPath() -> std::filesystem::path {
#ifdef __APPLE__
  auto program_path = std::array<char, PATH_MAX>{};
  std::uint32_t buf_len = program_path.size();
  std::ignore = _NSGetExecutablePath(program_path.data(), &buf_len);
  return { program_path.data() };
#else
  auto error = std::error_code{};
  return std::filesystem::read_symlink("/proc/self/exe", error);
#endif
}

}  // namespace

namespace grape::utils {

//-------------------------------------------------------------------------------------------------
auto getHostName() -> std::string {
  static const auto host_name = [] -> std::string {
    static constexpr auto MAX_LENGTH = 255UZ;  // POSIX limit
    auto name = std::array<char, MAX_LENGTH + 1>{};
    std::ignore = ::gethostname(name.data(), MAX_LENGTH);
    return { name.data() };
  }();  // cache result
  return host_name;
}

//-------------------------------------------------------------------------------------------------
auto getSystemName() -> std::string {
  static const auto system_name = [] -> std::string {
    // NOLINTNEXTLINE(concurrency-mt-unsafe)
    if (const auto* const name = std::getenv("SYSTEM_NAME"); name != nullptr and *name != '\0') {
      return name;
    }
    if (const auto path = resolveFilePath("system_name"); path.has_value()) {
      auto file = std::ifstream(*path);
      auto name = std::string{};
      if (std::getline(file, name) and not name.empty()) {
        return name;
      }
    }
    return getHostName();
  }();  // cache result
  return system_name;
}

//-------------------------------------------------------------------------------------------------
auto getProgramPath() -> std::filesystem::path {
  // cache the result for subsequent calls
  static const auto program_path = readProgramPath();
  return program_path;
}

//-------------------------------------------------------------------------------------------------
auto getProgramName() -> std::string {
  return getProgramPath().filename().string();
}

//-------------------------------------------------------------------------------------------------
auto getUserHomePath() -> std::filesystem::path {
  static const auto home_dir = [] -> std::filesystem::path {
    // NOLINTBEGIN(concurrency-mt-unsafe)
    if (const auto* const home = std::getenv("HOME"); home != nullptr and *home != '\0') {
      return home;
    }
    // Users may have no entry in the database. Eg: in containers
    const auto* const user = getpwuid(getuid());
    return (user != nullptr) ? user->pw_dir : "/";
    // NOLINTEND(concurrency-mt-unsafe)
  }();  // cache result
  return home_dir;
}

//-------------------------------------------------------------------------------------------------
auto getSearchPaths() -> const std::vector<std::filesystem::path>& {
  static const auto paths = [] -> std::vector<std::filesystem::path> {
    const auto app_path = getProgramPath().parent_path();
    const auto app_name = getProgramName();
    const auto home_path = getUserHomePath();
    return std::vector<std::filesystem::path>{
      home_path / ("." + app_name),         //
      ("/etc/opt/" + app_name),             //
      app_path / ("../share/" + app_name),  //
      home_path / ".grape",                 //
      "/etc/opt/grape",                     //
      app_path / "../share/grape",          //
    };
  }();
  return paths;
}

//-------------------------------------------------------------------------------------------------
auto resolveFilePath(const std::filesystem::path& file_name)
    -> std::optional<std::filesystem::path> {
  auto error = std::error_code{};  // files that cannot be accessed count as not found
  // try the user-specified path first...
  if (std::filesystem::is_regular_file(file_name, error)) {
    return std::filesystem::absolute(file_name);
  }
  // otherwise search for it...
  const auto& search_dirs = grape::utils::getSearchPaths();
  for (const auto& dir : search_dirs) {
    auto full_path = dir / file_name;
    if (std::filesystem::is_regular_file(full_path, error)) {
      return full_path;
    }
  }
  return std::nullopt;
}

}  // namespace grape::utils
