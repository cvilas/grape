//=================================================================================================
// Copyright (C) 2023 GRAPE Contributors
//=================================================================================================

#pragma once

#include <cerrno>
#include <filesystem>
#include <format>
#include <span>
#include <string>
#include <system_error>

#include <fcntl.h>
#include <unistd.h>

#include "grape/exception.h"
#include "grape/log/record.h"
#include "grape/log/sinks/sink.h"

namespace grape::log {

/// Log sink that writes to a file
template <Formatter F>
class FileSink final : public Sink {
public:
  /// Constructs a log sink that writes to the specified file.
  /// @param file_path Path to the file to write to
  /// @param append If true, appends to the file. Otherwise, overwrites it.
  /// @throws Exception if the file cannot be opened
  /// @note The file is opened in append mode by default.
  explicit FileSink(const std::filesystem::path& file_path, bool append = true) {
    static constexpr auto PERMISSIONS = 0666;  // as for std::ofstream, less the umask
    const auto flags = O_WRONLY | O_CREAT | O_CLOEXEC | (append ? O_APPEND : O_TRUNC);
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
    fd_ = ::open(file_path.c_str(), flags, PERMISSIONS);
    if (fd_ < 0) {
      const auto err = std::error_code(errno, std::system_category());
      panic(std::format("Unable to open {}: {}", file_path.string(), err.message()));
    }
  }

  /// Writes the batch to the file in one go. Unbuffered, so it recovers once a failure such as a
  /// full disk clears.
  /// @throws Exception if the batch is not fully written. Part of it may have been.
  void write(std::span<const Record> records) override {
    buffer_.clear();
    for (const auto& rec : records) {
      buffer_ += F::format(rec);
      buffer_ += '\n';
    }
    auto remaining = std::span<const char>{ buffer_ };
    while (not remaining.empty()) {
      const auto num_written = ::write(fd_, remaining.data(), remaining.size());
      if (num_written < 0) {
        if (errno == EINTR) {
          continue;
        }
        const auto err = std::error_code(errno, std::system_category());
        panic(std::format("Unable to write to log file: {}", err.message()));
      }
      remaining = remaining.subspan(static_cast<std::size_t>(num_written));
    }
  }

  ~FileSink() override {
    ::close(fd_);
  }

  FileSink(const FileSink&) = delete;
  FileSink(FileSink&&) = delete;
  auto operator=(const FileSink&) = delete;
  auto operator=(FileSink&&) = delete;

private:
  int fd_{ -1 };
  std::string buffer_;
};

}  // namespace grape::log
