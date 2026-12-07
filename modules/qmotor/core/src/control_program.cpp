//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/qmotor/control_program.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

#include "grape/exception.h"
#include "grape/script/script.h"

namespace grape::qmotor {

void Runner::Config::configure(const script::ConfigTable& table) {
  const auto interval_us = table.readOrThrow<int>("interval_us");
  const auto duration_us = table.readOrThrow<int>("duration_us");
  const auto snapshot_capacity = table.readOrThrow<int>("snapshot_capacity");
  const auto update_capacity = table.readOrThrow<int>("update_capacity");
  if (interval_us <= 0 || duration_us < 0 || snapshot_capacity <= 0 || update_capacity <= 0) {
    throw std::invalid_argument("Invalid control interval, duration or buffer capacity");
  }
  interval = std::chrono::microseconds{ interval_us };
  duration = std::chrono::microseconds{ duration_us };
  buffers.snap_buffer_capacity = static_cast<std::size_t>(snapshot_capacity);
  buffers.sync_buffer_capacity = static_cast<std::size_t>(update_capacity);
}

Runner::Runner(ControlProgram& program, const Config& config, probe::Controller::Receiver&& receiver)
  : program_(program), config_(config) {
  if (config_.interval <= std::chrono::microseconds::zero() ||
      config_.duration < std::chrono::microseconds::zero() ||
      config_.buffers.snap_buffer_capacity == 0 || config_.buffers.sync_buffer_capacity == 0) {
    throw std::invalid_argument("Invalid control interval, duration or buffer capacity");
  }

  auto pins = probe::PinConfig{};
  pins.pin("time", elapsed_seconds_, probe::Signal::Role::Timestamp);
  program_.pin(pins);
  std::ignore = pins.sort();
  signals_ = pins.signals();
  for (auto it = signals_.begin(); it != signals_.end(); ++it) {
    if (it->name.str().empty() || it->num_elements == 0 ||
        (it != signals_.begin() && it->role == probe::Signal::Role::Timestamp) ||
        std::find_if(signals_.begin(), it, [&](const auto& other) {
          return other.name.str() == it->name.str();
        }) != it) {
      throw std::invalid_argument("Invalid or duplicate control-program signal");
    }
  }
  probe_ = std::make_unique<probe::Controller>(std::move(pins), config_.buffers,
                                               std::move(receiver));

  auto thread_config = realtime::Thread::Config{};
  thread_config.name = "qmotor";
  thread_config.interval = config_.interval;
  thread_config.setup = [this] {
    try {
      elapsed_seconds_ = 0;
      probe_->sync();
      program_.start();
      start_time_ = realtime::Thread::ProcessClock::now();
      state_.store(State::Running, std::memory_order_release);
      return true;
    } catch (...) {
      recordError();
      finishRun();
      return false;
    }
  };
  thread_config.process = [this] {
    try {
      const auto now = realtime::Thread::ProcessClock::now();
      elapsed_seconds_ = std::chrono::duration<double>(now - start_time_).count();
      if (config_.duration != std::chrono::microseconds::zero() &&
          now - start_time_ >= config_.duration) {
        return false;
      }
      probe_->sync();
      const auto keep_running = program_.process(elapsed_seconds_);
      const auto result = probe_->snap();
      if (result == probe::Controller::Error::BufferUnavailable) {
        dropped_snapshots_.fetch_add(1, std::memory_order_relaxed);
      } else if (result != probe::Controller::Error::None) {
        throw std::runtime_error("Unable to capture control-program snapshot");
      }
      return keep_running;
    } catch (...) {
      recordError();
      return false;
    }
  };
  thread_config.teardown = [this] { finishRun(); };
  thread_ = std::make_unique<realtime::Thread>(std::move(thread_config));
}

Runner::~Runner() {
  stop();
  try {
    rethrowError();
  } catch (...) {
    Exception::print();
  }
}

void Runner::start() {
  const auto current = state();
  if (current != State::Idle) {
    throw std::logic_error("Control program is not idle");
  }
  thread_->stop();
  probe_->flush();
  dropped_snapshots_.store(0, std::memory_order_relaxed);
  state_.store(State::Starting, std::memory_order_release);
  try {
    thread_->start();
  } catch (...) {
    state_.store(State::Idle, std::memory_order_release);
    throw;
  }
}

void Runner::stop() noexcept {
  thread_->stop();
}

void Runner::flush() {
  probe_->flush();
}

auto Runner::set(std::string_view name, double value) -> probe::Controller::Error {
  const auto signal = std::find_if(signals_.begin(), signals_.end(),
                                   [&](const auto& item) { return item.name.str() == name; });
  if (signal == signals_.end()) {
    return probe::Controller::Error::SignalNotFound;
  }
  if (signal->role != probe::Signal::Role::Control) {
    return probe::Controller::Error::RoleMismatch;
  }
  if (signal->type != probe::TypeId::Float64) {
    return probe::Controller::Error::TypeMismatch;
  }
  if (signal->num_elements != 1) {
    return probe::Controller::Error::SizeMismatch;
  }
  return probe_->qset(name, value);
}

auto Runner::state() const noexcept -> State {
  return state_.load(std::memory_order_acquire);
}

auto Runner::droppedSnapshots() const noexcept -> std::uint64_t {
  return dropped_snapshots_.load(std::memory_order_relaxed);
}

auto Runner::signals() const noexcept -> std::span<const probe::Signal> {
  return signals_;
}

void Runner::rethrowError() {
  if (state() != State::Fault) {
    return;
  }
  thread_->stop();
  auto error = std::exchange(error_, {});
  auto cleanup_error = std::exchange(cleanup_error_, {});
  state_.store(State::Idle, std::memory_order_release);
  if (cleanup_error) {
    if (error) {
      try {
        std::rethrow_exception(error);
      } catch (...) {
        Exception::print();
      }
    }
    std::rethrow_exception(cleanup_error);
  }
  if (error) {
    std::rethrow_exception(error);
  }
}

void Runner::recordError() noexcept {
  if (!error_) {
    error_ = std::current_exception();
  }
}

void Runner::finishRun() noexcept {
  state_.store(State::Stopping, std::memory_order_release);
  try {
    program_.stop();
  } catch (...) {
    cleanup_error_ = std::current_exception();
  }
  state_.store((error_ || cleanup_error_) ? State::Fault : State::Idle, std::memory_order_release);
}

}  // namespace grape::qmotor
