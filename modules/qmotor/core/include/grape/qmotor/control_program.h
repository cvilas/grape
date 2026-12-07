//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <memory>
#include <vector>

#include "grape/probe/controller.h"
#include "grape/realtime/thread.h"

namespace grape::script {
class ConfigTable;
}

namespace grape::qmotor {

/// User-supplied control algorithm. The program must outlive its Runner.
class ControlProgram {
public:
  virtual ~ControlProgram() = default;

  /// Called before pins are registered or the control thread is started.
  virtual void configure(const script::ConfigTable& config) = 0;
  /// Register variables whose storage remains valid for the lifetime of the Runner.
  /// Controllable variables must be mutable; probe::PinConfig accepts const references.
  virtual void pin(probe::PinConfig& pins) = 0;
  /// Called in the control thread at the start of each run.
  virtual void start() = 0;
  /// Called once per control cycle. Return false to end the current run.
  virtual auto process(double elapsed_seconds) -> bool = 0;
  /// Called in the control thread after each run, including failed starts and steps.
  virtual void stop() = 0;
};

/// Executes one ControlProgram on a realtime::Thread and captures probe snapshots.
/// Lifecycle methods and flush() must be called by one non-realtime thread.
class Runner {
public:
  struct Config {
    /// Reads the control table in a Grape configuration script.
    void configure(const script::ConfigTable& table);
    std::chrono::microseconds interval{ 1000 };
    /// Zero means no duration limit.
    std::chrono::microseconds duration{ 0 };
    probe::BufferConfig buffers{ .snap_buffer_capacity = 4096, .sync_buffer_capacity = 64 };
  };

  enum class State : std::uint8_t { Idle, Starting, Running, Stopping, Fault };

  Runner(ControlProgram& program, const Config& config, probe::Controller::Receiver&& receiver);
  ~Runner();
  Runner(const Runner&) = delete;
  Runner(Runner&&) = delete;
  auto operator=(const Runner&) -> Runner& = delete;
  auto operator=(Runner&&) -> Runner& = delete;

  /// Start an idle or completed run; a fault must first be consumed with rethrowError().
  void start();
  /// Request stop and wait for the control thread, including stop() cleanup.
  void stop() noexcept;
  /// Flush captured snapshots from the non-realtime thread.
  void flush();
  /// Queue a scalar double parameter update for the beginning of a subsequent control cycle.
  [[nodiscard]] auto set(std::string_view name, double value) -> probe::Controller::Error;
  [[nodiscard]] auto state() const noexcept -> State;
  [[nodiscard]] auto droppedSnapshots() const noexcept -> std::uint64_t;
  [[nodiscard]] auto signals() const noexcept -> std::span<const probe::Signal>;
  /// After the thread has stopped, clear and rethrow its error, if any.
  void rethrowError();

private:
  void recordError() noexcept;
  void finishRun() noexcept;

  ControlProgram& program_;
  Config config_;
  double elapsed_seconds_{};
  std::vector<probe::Signal> signals_;
  std::unique_ptr<probe::Controller> probe_;
  std::unique_ptr<realtime::Thread> thread_;
  realtime::Thread::ProcessClock::time_point start_time_{};
  std::atomic<State> state_{ State::Idle };
  std::atomic<std::uint64_t> dropped_snapshots_{ 0 };
  std::exception_ptr error_;
  std::exception_ptr cleanup_error_;
};

}  // namespace grape::qmotor
