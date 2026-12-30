//=================================================================================================
// Copyright (C) 2023 GRAPE Contributors
//=================================================================================================

#include "grape/script/script.h"

#include <lua.hpp>  // for Lua C API (provides extern "C" wrapper for C++)

namespace grape::script {

namespace {

//-------------------------------------------------------------------------------------------------
// Replaces the table at the top of the stack with the item at a key, where '.' separates the names
// of nested tables.
// Uses raw access because errors raised by metamethods abort the process outside protected calls.
auto pushItem(lua_State* state, std::string_view key) -> std::expected<void, ConfigTable::Error> {
  while (true) {
    const auto end = key.find('.');
    const auto name = key.substr(0, end);
    lua_pushlstring(state, name.data(), name.size());
    if (lua_rawget(state, -2) == LUA_TNIL) {
      return std::unexpected(ConfigTable::Error::NotFound);
    }
    lua_remove(state, -2);
    if (end == std::string_view::npos) {
      return {};
    }
    if (not lua_istable(state, -1)) {
      return std::unexpected(ConfigTable::Error::Unparsable);
    }
    key.remove_prefix(end + 1);
  }
}

//-------------------------------------------------------------------------------------------------
// Replaces the table at the top of the stack with the item at an array index
auto pushItem(lua_State* state, std::size_t index) -> std::expected<void, ConfigTable::Error> {
  if (index >= lua_rawlen(state, -1)) {
    return std::unexpected(ConfigTable::Error::NotFound);
  }
  // Lua indices start at one
  if (lua_rawgeti(state, -1, static_cast<lua_Integer>(index) + 1) == LUA_TNIL) {
    return std::unexpected(ConfigTable::Error::NotFound);
  }
  lua_remove(state, -2);
  return {};
}

}  // namespace

//=================================================================================================
auto ConfigScript::fromFile(const std::filesystem::path& path) -> ConfigScript {
  auto script = ConfigScript();
  script.run(luaL_loadfile(script.lua_state_.get(), path.c_str()));
  return script;
}

//-------------------------------------------------------------------------------------------------
auto ConfigScript::fromString(std::string_view script_string) -> ConfigScript {
  auto script = ConfigScript();
  script.run(luaL_loadbuffer(script.lua_state_.get(), script_string.data(), script_string.size(),
                             "=script"));
  return script;
}

//-------------------------------------------------------------------------------------------------
ConfigScript::ConfigScript() : lua_state_(luaL_newstate(), lua_close) {
  auto* const state = lua_state_.get();
  luaL_openlibs(state);

  // Give the script a globals table of its own, that finds the standard libraries through its
  // metatable. Keeps library names (eg: 'debug', 'table') out of the configuration.
  lua_newtable(state);
  lua_pushvalue(state, -1);
  lua_setfield(state, -2, LUA_GNAME);
  lua_newtable(state);
  lua_pushglobaltable(state);
  lua_setfield(state, -2, "__index");
  lua_setmetatable(state, -2);
  lua_rawseti(state, LUA_REGISTRYINDEX, LUA_RIDX_GLOBALS);
}

//-------------------------------------------------------------------------------------------------
void ConfigScript::run(int load_status) {
  auto* const state = lua_state_.get();
  if (load_status != LUA_OK or lua_pcall(state, 0, 0, 0) != LUA_OK) {
    const auto* const message = lua_tostring(state, -1);  // null if the script raised a non-string
    panic(std::format("Unloadable: {}", message != nullptr ? message : "unknown error"));
  }
}

//-------------------------------------------------------------------------------------------------
auto ConfigScript::table() const -> ConfigTable {
  auto* const state = lua_state_.get();
  lua_pushglobaltable(state);
  return { lua_state_, luaL_ref(state, LUA_REGISTRYINDEX), "" };
}

//=================================================================================================
ConfigTable::ConfigTable(std::shared_ptr<lua_State> lua_state, int lua_table_ref, std::string path)
  : lua_state_(std::move(lua_state)), lua_table_ref_(lua_table_ref), path_(std::move(path)) {
}

//-------------------------------------------------------------------------------------------------
ConfigTable::~ConfigTable() {
  if (lua_state_ != nullptr) {
    luaL_unref(lua_state_.get(), LUA_REGISTRYINDEX, lua_table_ref_);
  }
}

//-------------------------------------------------------------------------------------------------
auto ConfigTable::size() const -> std::size_t {
  auto* const state = lua_state_.get();
  lua_rawgeti(state, LUA_REGISTRYINDEX, lua_table_ref_);
  const auto size = lua_rawlen(state, -1);
  lua_pop(state, 1);
  return size;
}

//-------------------------------------------------------------------------------------------------
auto ConfigTable::pathTo(const std::string& key) const -> std::string {
  return path_.empty() ? key : std::format("{}.{}", path_, key);
}

//-------------------------------------------------------------------------------------------------
auto ConfigTable::pathTo(std::size_t index) const -> std::string {
  return std::format("{}[{}]", path_, index);
}

//-------------------------------------------------------------------------------------------------
template <typename T, typename Key>
auto ConfigTable::readNative(const Key& key) const -> std::expected<T, Error> {
  auto* const state = lua_state_.get();
  lua_rawgeti(state, LUA_REGISTRYINDEX, lua_table_ref_);

  const auto parse = [&] -> std::expected<T, Error> {
    // Check the type first: Lua converts between strings and numbers implicitly
    const auto type = lua_type(state, -1);
    if constexpr (std::same_as<T, bool>) {
      if (type == LUA_TBOOLEAN) {
        return lua_toboolean(state, -1) != 0;
      }
    } else if constexpr (std::same_as<T, std::int64_t>) {
      auto is_integer = 0;
      const auto value = lua_tointegerx(state, -1, &is_integer);
      if (type == LUA_TNUMBER and is_integer != 0) {
        return value;
      }
    } else if constexpr (std::same_as<T, double>) {
      if (type == LUA_TNUMBER) {
        return lua_tonumber(state, -1);
      }
    } else if constexpr (std::same_as<T, std::string>) {
      if (type == LUA_TSTRING) {
        std::size_t length = 0;
        const auto* const data = lua_tolstring(state, -1, &length);
        return std::string(data, length);
      }
    } else if constexpr (std::same_as<T, ConfigTable>) {
      if (type == LUA_TTABLE) {
        return ConfigTable(lua_state_, luaL_ref(state, LUA_REGISTRYINDEX), pathTo(key));
      }
    }
    return std::unexpected(Error::Unparsable);
  };

  auto result = pushItem(state, key).and_then(parse);
  lua_settop(state, 0);
  return result;
}

//-------------------------------------------------------------------------------------------------
// clang-format off
template auto ConfigTable::readNative(const std::string&) const -> std::expected<bool, Error>;
template auto ConfigTable::readNative(const std::string&) const -> std::expected<std::int64_t, Error>;
template auto ConfigTable::readNative(const std::string&) const -> std::expected<double, Error>;
template auto ConfigTable::readNative(const std::string&) const -> std::expected<std::string, Error>;
template auto ConfigTable::readNative(const std::string&) const -> std::expected<ConfigTable, Error>;
template auto ConfigTable::readNative(const std::size_t&) const -> std::expected<bool, Error>;
template auto ConfigTable::readNative(const std::size_t&) const -> std::expected<std::int64_t, Error>;
template auto ConfigTable::readNative(const std::size_t&) const -> std::expected<double, Error>;
template auto ConfigTable::readNative(const std::size_t&) const -> std::expected<std::string, Error>;
template auto ConfigTable::readNative(const std::size_t&) const -> std::expected<ConfigTable, Error>;
// clang-format on

}  // namespace grape::script
