//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "async_sorter.h"

#include <utility>

namespace grape::splat {

//-------------------------------------------------------------------------------------------------
AsyncSorter::AsyncSorter(std::shared_ptr<const std::vector<Vec3>> positions,
                         ResultCallback&& on_result)
  : positions_(std::move(positions))
  , on_result_(std::move(on_result))
  , worker_([this](const std::stop_token& st) { run(st); }) {
}

//-------------------------------------------------------------------------------------------------
void AsyncSorter::request(const Mat4& view) {
  {
    const auto lock = std::scoped_lock(shared_->mutex);
    shared_->pending = view;
  }
  shared_->cond.notify_one();
}

//-------------------------------------------------------------------------------------------------
auto AsyncSorter::hasResult() const -> bool {
  const auto lock = std::scoped_lock(shared_->mutex);
  return shared_->has_result;
}

//-------------------------------------------------------------------------------------------------
void AsyncSorter::take(const std::function<void(std::span<const std::uint32_t>)>& use) {
  const auto lock = std::scoped_lock(shared_->mutex);
  if (std::exchange(shared_->has_result, false)) {
    use(shared_->result);
  }
}

//-------------------------------------------------------------------------------------------------
void AsyncSorter::run(const std::stop_token& stop) {
  while (not stop.stop_requested()) {
    auto view = Mat4{};
    {
      auto lock = std::unique_lock(shared_->mutex);
      if (not shared_->cond.wait(lock, stop, [this] { return shared_->pending.has_value(); })) {
        return;
      }
      view = std::exchange(shared_->pending, std::nullopt).value_or(Mat4{});
    }
    working_ = sorter_.sort(*positions_, view, std::move(working_));
    {
      // Publish by swapping, so both vectors keep their capacity for the next sort
      const auto lock = std::scoped_lock(shared_->mutex);
      std::swap(working_, shared_->result);
      shared_->has_result = true;
    }
    if (on_result_) {
      on_result_();
    }
  }
}

}  // namespace grape::splat
