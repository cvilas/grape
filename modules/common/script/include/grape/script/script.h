//=================================================================================================
// Copyright (C) 2023 GRAPE Contributors
//=================================================================================================

#pragma once

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#include "grape/exception.h"
#include "grape/utils/enums.h"

struct lua_State;  //!< Internal detail. Don't worry about it!

namespace grape::script {

class ConfigTable;  //!< Forward declaration. Interface description is further down

/// Integers that can be parsed from a configuration script. Excludes bool and character types.
template <typename T>
concept ParsableInteger = std::same_as<T, signed char> || std::same_as<T, unsigned char> ||  //
                          std::same_as<T, short> || std::same_as<T, unsigned short> ||
                          std::same_as<T, int> || std::same_as<T, unsigned int> ||  //
                          std::same_as<T, long> || std::same_as<T, unsigned long> ||
                          std::same_as<T, long long> || std::same_as<T, unsigned long long>;

/// Data types that can be parsed from a configuration script
template <typename T>
concept Parsable = std::same_as<T, bool> || ParsableInteger<T> ||        //
                   std::same_as<T, float> || std::same_as<T, double> ||  //
                   std::same_as<T, std::string> || std::same_as<T, ConfigTable>;

//=================================================================================================
/// Runs a configuration script and provides access to its global variables as a table.
///
/// Scripts have access to all Lua standard libraries, including those that run programs and modify
/// files. Only load scripts from trusted sources.
class ConfigScript {
public:
  /// Runs a script file. Throws on error.
  [[nodiscard]] static auto fromFile(const std::filesystem::path& path) -> ConfigScript;

  /// Runs a script held in a string. Throws on error.
  [[nodiscard]] static auto fromString(std::string_view script) -> ConfigScript;

  /// @return top level configuration table
  [[nodiscard]] auto table() const -> ConfigTable;

private:
  ConfigScript();
  void run(int load_status);
  std::shared_ptr<lua_State> lua_state_;
};

//=================================================================================================
/// A configuration table is a collection of key-value pairs or an array of values. See example
/// programs for usage.
///
/// Values are read as written in the script. Metatables have no effect.
///
/// Not thread-safe: use a script, and all tables that originate from it, from one thread at a time.
class ConfigTable {
public:
  enum class Error : std::uint8_t {
    NotFound,    //!< Key or index not found
    Unparsable,  //!< Value cannot be represented in the user requested data type
  };

  /// Reads the value at a key
  /// @tparam T The value data type
  /// @param key The key to read. Use '.' to reach into nested tables. Eg: "robot.pose.x"
  /// @return The value if found, error code otherwise.
  template <Parsable T>
  [[nodiscard]] auto read(const std::string& key) const -> std::expected<T, Error>;

  /// Reads the value at an array index
  /// @tparam T The value data type
  /// @param index The location within the array to read from. Indices start at zero.
  /// @return The value if found, error code otherwise.
  template <Parsable T>
  [[nodiscard]] auto read(std::size_t index) const -> std::expected<T, Error>;

  /// Convenience method that throws instead
  template <Parsable T>
  [[nodiscard]] auto readOrThrow(const std::string& key) const -> T;

  /// Convenience method that throws instead
  template <Parsable T>
  [[nodiscard]] auto readOrThrow(std::size_t index) const -> T;

  /// Returns the number of elements in the table if the table is an array, else 0
  [[nodiscard]] auto size() const -> std::size_t;

  ~ConfigTable();
  ConfigTable(ConfigTable&& other) noexcept = default;

  auto operator=(ConfigTable&& other) noexcept -> ConfigTable& = delete;
  ConfigTable(const ConfigTable&) = delete;
  auto operator=(const ConfigTable&) -> ConfigTable& = delete;

private:
  friend ConfigScript;

  /// @param lua_state Lua interpreter state
  /// @param lua_table_ref Reference to the table in the registry
  /// @param path Location of the table in the script, for error messages
  ConfigTable(std::shared_ptr<lua_State> lua_state, int lua_table_ref, std::string path);

  /// Type that holds any value of type T in the script
  template <Parsable T>
  using Native = std::conditional_t<ParsableInteger<T>, std::int64_t,
                                    std::conditional_t<std::floating_point<T>, double, T>>;

  /// Converts a value from the script to the user requested type
  template <Parsable T>
  [[nodiscard]] static auto convert(Native<T> value) -> std::expected<T, Error>;

  /// Reads a value as one of the Native types
  template <typename T, typename Key>
  [[nodiscard]] auto readNative(const Key& key) const -> std::expected<T, Error>;

  [[nodiscard]] auto pathTo(const std::string& key) const -> std::string;
  [[nodiscard]] auto pathTo(std::size_t index) const -> std::string;

  std::shared_ptr<lua_State> lua_state_;
  int lua_table_ref_;
  std::string path_;
};

//-------------------------------------------------------------------------------------------------
// Defined in the source file, to keep Lua out of this header
// clang-format off
extern template auto ConfigTable::readNative(const std::string&) const -> std::expected<bool, Error>;
extern template auto ConfigTable::readNative(const std::string&) const -> std::expected<std::int64_t, Error>;
extern template auto ConfigTable::readNative(const std::string&) const -> std::expected<double, Error>;
extern template auto ConfigTable::readNative(const std::string&) const -> std::expected<std::string, Error>;
extern template auto ConfigTable::readNative(const std::string&) const -> std::expected<ConfigTable, Error>;
extern template auto ConfigTable::readNative(const std::size_t&) const -> std::expected<bool, Error>;
extern template auto ConfigTable::readNative(const std::size_t&) const -> std::expected<std::int64_t, Error>;
extern template auto ConfigTable::readNative(const std::size_t&) const -> std::expected<double, Error>;
extern template auto ConfigTable::readNative(const std::size_t&) const -> std::expected<std::string, Error>;
extern template auto ConfigTable::readNative(const std::size_t&) const -> std::expected<ConfigTable, Error>;
// clang-format on

//-------------------------------------------------------------------------------------------------
constexpr auto toString(ConfigTable::Error code) -> std::string_view {
  return enums::name(code);
}

//-------------------------------------------------------------------------------------------------
template <Parsable T>
auto ConfigTable::convert(Native<T> value) -> std::expected<T, Error> {
  if constexpr (ParsableInteger<T>) {
    if (not std::in_range<T>(value)) {
      return std::unexpected(Error::Unparsable);
    }
  }
  return static_cast<T>(std::move(value));
}

//-------------------------------------------------------------------------------------------------
template <Parsable T>
auto ConfigTable::read(const std::string& key) const -> std::expected<T, Error> {
  return readNative<Native<T>>(key).and_then(convert<T>);
}

//-------------------------------------------------------------------------------------------------
template <Parsable T>
auto ConfigTable::read(std::size_t index) const -> std::expected<T, Error> {
  return readNative<Native<T>>(index).and_then(convert<T>);
}

//-------------------------------------------------------------------------------------------------
template <Parsable T>
auto ConfigTable::readOrThrow(const std::string& key) const -> T {
  auto result = read<T>(key);
  if (not result) {
    panic(std::format("Error reading {}: {}", pathTo(key), toString(result.error())));
  }
  return std::move(result).value();
}

//-------------------------------------------------------------------------------------------------
template <Parsable T>
auto ConfigTable::readOrThrow(std::size_t index) const -> T {
  auto result = read<T>(index);
  if (not result) {
    panic(std::format("Error reading {}: {}", pathTo(index), toString(result.error())));
  }
  return std::move(result).value();
}

}  // namespace grape::script
