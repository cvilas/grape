//=================================================================================================
// Copyright (C) 2023 GRAPE Contributors
//=================================================================================================

#pragma once

#include <concepts>
#include <string>

namespace grape::log {

struct Record;

//=================================================================================================
/// Interface for log record text formatters, for use with log sinks
template <typename T>
concept Formatter = requires(const Record& record) {
  { T::format(record) } -> std::same_as<std::string>;
};

//=================================================================================================
/// Abstract interface for log sinks
struct Sink {
  virtual ~Sink();
  virtual void write(const Record& record) = 0;

  /// Called by the logger after it has written each batch of records. Sinks that buffer output
  /// should pass it on here, rather than after every record.
  virtual void flush() {
  }

  Sink(Sink const&) = delete;
  Sink(Sink&&) = default;
  auto operator=(Sink const&) = delete;
  auto operator=(Sink&&) -> Sink& = default;

protected:
  Sink() = default;
};
}  // namespace grape::log
