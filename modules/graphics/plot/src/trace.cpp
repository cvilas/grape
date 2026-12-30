//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/plot/trace.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace {
constexpr auto QUEUE_CAPACITY = 1024UZ;
}

namespace grape::plot {

//-------------------------------------------------------------------------------------------------
Trace::Trace(std::string name, Color color, std::size_t max_history)
  : incoming_({ .frame_length = sizeof(Sample), .num_frames = QUEUE_CAPACITY })
  , name_(std::move(name))
  , color_(color)
  , ring_(2 * max_history) {
}

//-------------------------------------------------------------------------------------------------
void Trace::addData(const Sample& sample) {
  if (not std::isfinite(sample.x) or not std::isfinite(sample.y) or sample.x < last_x_) {
    return;
  }
  last_x_ = sample.x;
  std::ignore = incoming_.visitToWrite(
      [&](std::span<std::byte> frame) { std::memcpy(frame.data(), &sample, sizeof(Sample)); });
}

//-------------------------------------------------------------------------------------------------
auto Trace::history() -> std::span<const Sample> {
  const auto capacity = ring_.size() / 2;
  while (incoming_.visitToRead([this, capacity](std::span<const std::byte> frame) {
    auto sample = Sample{};
    std::memcpy(&sample, frame.data(), sizeof(Sample));
    ring_.at(next_) = sample;
    ring_.at(next_ + capacity) = sample;
    next_ = (next_ + 1) % capacity;
    size_ = std::min(size_ + 1, capacity);
  })) {
  }
  return std::span{ ring_ }.subspan(next_ + capacity - size_, size_);
}

}  // namespace grape::plot
