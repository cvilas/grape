//=================================================================================================
// Copyright (C) 2027 GRAPE Contributors
//=================================================================================================

#pragma once

#include <memory>

#include "drawing.h"

namespace grape::nav_display {

//=================================================================================================
/// Window that shows a drawing, scaled to fit. Use from the main thread only.
///
/// F11 toggles full screen. Esc closes the window.
class Window {
public:
  /// @param width Width of the drawing, and initial width of the window
  /// @param height Height of the same
  Window(const char* title, double width, double height);

  /// Processes user input
  /// @return false once the window is closed, or the program is asked to exit (ctrl-c)
  [[nodiscard]] auto processEvents() -> bool;

  /// Shows a drawing. Waits for the display to be ready for a new frame.
  void render(const Drawing& drawing);

  ~Window();
  Window(const Window&) = delete;
  Window(Window&&) = delete;
  auto operator=(const Window&) = delete;
  auto operator=(Window&&) = delete;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace grape::nav_display
