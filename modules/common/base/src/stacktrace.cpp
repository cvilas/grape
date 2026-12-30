//=================================================================================================
// Copyright (C) 2023 GRAPE Contributors
//=================================================================================================

#include "grape/stacktrace.h"

#include <array>
#include <cstdlib>
#include <memory>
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
  trace.symbol_list_.resize(static_cast<std::size_t>(frame_count));

  for (auto i = 1U; std::cmp_less(i, frame_count); ++i) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
    auto symbol_str = std::string(symbols.get()[i]);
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

    trace.symbol_list_.at(i - 1) = symbol_str;
  }

  return trace;
}

//-------------------------------------------------------------------------------------------------
auto StackTrace::trace() const -> std::span<const std::string> {
  return symbol_list_;
}

}  // namespace grape
