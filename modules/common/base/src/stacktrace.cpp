//=================================================================================================
// Copyright (C) 2023 GRAPE Contributors
//=================================================================================================

#include "grape/stacktrace.h"

#include <array>
#include <cstdlib>
#include <memory>
#include <ranges>
#include <span>
#include <string>
#include <utility>

#include <cxxabi.h>
#include <execinfo.h>

namespace grape {

namespace {

//-------------------------------------------------------------------------------------------------
// Transforms C++ ABI identifiers to names used in the source code
auto demangle(const char* mangled_name) -> std::string {
  auto status = -1;
  const auto result = std::unique_ptr<char, void (*)(void*)>{
    abi::__cxa_demangle(mangled_name, nullptr, nullptr, &status),  //
    std::free                                                      //
  };
  return { (status == 0) ? result.get() : mangled_name };
}

}  // namespace

//-------------------------------------------------------------------------------------------------
auto StackTrace::current() -> StackTrace {
  StackTrace trace;

  auto stack_frames = std::array<void*, MAX_FRAMES + 1>{};
  const auto frame_count = backtrace(stack_frames.data(), MAX_FRAMES);
  const auto symbols = std::unique_ptr<char*, void (*)(void*)>(
      backtrace_symbols(stack_frames.data(), frame_count), std::free);
  const auto frames = std::span{ symbols.get(), static_cast<std::size_t>(frame_count) };
  trace.symbol_list_.reserve(frames.size());

  for (const char* const symbol : frames | std::views::drop(1)) {
    auto symbol_str = std::string(symbol);
    const auto name_begin = symbol_str.find('(');
    const auto name_end = symbol_str.find('+', name_begin);

    if (name_begin != std::string::npos && name_end != std::string::npos) {
      const auto mangled_name = symbol_str.substr(name_begin + 1, name_end - name_begin - 1);
      const auto demangled = demangle(mangled_name.c_str());
      const auto prefix = symbol_str.substr(0, name_begin + 1);
      const auto suffix = symbol_str.substr(name_end);
      symbol_str = prefix;
      symbol_str += demangled;
      symbol_str += suffix;
    }

    trace.symbol_list_.push_back(std::move(symbol_str));
  }

  return trace;
}

//-------------------------------------------------------------------------------------------------
auto StackTrace::trace() const -> std::span<const std::string> {
  return symbol_list_;
}

}  // namespace grape
