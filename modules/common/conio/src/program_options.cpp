//=================================================================================================
// Copyright (C) 2023 GRAPE Contributors
//=================================================================================================

#include "grape/conio/program_options.h"

#include <cstdlib>
#include <print>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace grape::conio {

namespace {
constexpr auto HELP_KEY = std::string_view{ "help" };
}  // namespace

//-------------------------------------------------------------------------------------------------
ProgramOptions::ProgramOptions(std::flat_map<std::string, Value, std::less<>>&& values,
                               std::vector<const char*>&& rest)
  : values_(std::move(values)), rest_(std::move(rest)) {
}

//-------------------------------------------------------------------------------------------------
ProgramDescription::ProgramDescription(std::string_view brief)
  : help_text_(std::format("{}\nOptions:\n--{} [optional]: This text!\n", brief, HELP_KEY)) {
}

//-------------------------------------------------------------------------------------------------
void ProgramDescription::declare(std::string_view key, std::string_view brief,
                                 std::string_view type, std::optional<std::string> default_text) {
  if (key == HELP_KEY) {
    panic(std::format("'{}' is a reserved option key", key));
  }
  if (default_text) {
    help_text_ += std::format("--{} [optional]: {}; (default: {}) [type: {}]\n", key, brief,
                              *default_text, type);
  } else {
    help_text_ += std::format("--{} [required]: {}. [type: {}]\n", key, brief, type);
  }
  const auto is_required = not default_text.has_value();
  const auto [it, inserted] = options_.try_emplace(
      std::string{ key },
      Declared{
          .value = { .text = std::move(default_text).value_or(""), .type = type },
          .is_required = is_required,
          .is_specified = false,
      });
  if (not inserted) {
    panic(std::format("Redeclared option: {}", key));
  }
}

//-------------------------------------------------------------------------------------------------
auto ProgramDescription::parse(int argc, const char* const* argv) && -> ProgramOptions {
  return parseArgs(argc, argv, true);
}

//-------------------------------------------------------------------------------------------------
auto ProgramDescription::parseKnown(int argc, const char* const* argv) && -> ProgramOptions {
  return parseArgs(argc, argv, false);
}

//-------------------------------------------------------------------------------------------------
auto ProgramDescription::parseArgs(int argc, const char* const* argv, bool strict)
    -> ProgramOptions {
  const auto args = std::span(argv, static_cast<std::size_t>(argc));
  auto rest = std::ranges::to<std::vector>(args | std::views::take(1));
  auto is_trailing = false;
  for (const char* const arg_cstr : args | std::views::drop(1)) {
    const auto arg = std::string_view{ arg_cstr };
    if (is_trailing) {
      rest.push_back(arg_cstr);
      continue;
    }
    if (arg == "--") {
      is_trailing = true;
      if (not strict) {
        rest.push_back(arg_cstr);
      }
      continue;
    }
    const auto is_option = arg.starts_with("--");
    const auto key_value = is_option ? arg.substr(2) : std::string_view{};
    const auto sep = key_value.find('=');
    const auto key = key_value.substr(0, sep);
    if (is_option and key == HELP_KEY) {
      std::print("{}", help_text_);
      std::exit(EXIT_SUCCESS);  // NOLINT(concurrency-mt-unsafe)
    }
    const auto it = is_option ? options_.find(key) : options_.end();
    if (it == options_.end()) {
      if (strict) {
        panic(std::format("Unexpected argument: {}", arg));
      }
      rest.push_back(arg_cstr);
      continue;
    }
    auto& option = it->second;
    if (sep != std::string_view::npos) {
      option.value.text = key_value.substr(sep + 1);
    } else if (option.value.type == getTypeName<bool>()) {
      option.value.text = "true";
    } else {
      panic(std::format("Missing value for option: {}", key));
    }
    option.is_specified = true;
  }

  auto values = std::flat_map<std::string, ProgramOptions::Value, std::less<>>{};
  for (auto&& [key, option] : options_) {
    if (option.is_required and not option.is_specified) {
      panic(std::format("Missing required option: {}", key));
    }
    values.try_emplace(key, std::move(option.value));
  }
  return { std::move(values), std::move(rest) };
}

}  // namespace grape::conio
