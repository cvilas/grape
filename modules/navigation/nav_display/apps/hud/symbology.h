//=================================================================================================
// Copyright (C) 2027 GRAPE Contributors
//=================================================================================================

#pragma once

#include <optional>

#include "drawing.h"
#include "grape/nav_interface/types.h"

namespace grape::nav_display {

/// The symbols fit in a display of this size, centred on the origin
constexpr auto HUD_WIDTH = 1024.;
constexpr auto HUD_HEIGHT = 720.;

//-------------------------------------------------------------------------------------------------
/// Red is for warnings, and nothing else
constexpr auto WARNING_COLOR = Color{ .red = 215U, .green = 0U, .blue = 0U };

//-------------------------------------------------------------------------------------------------
/// Draws the instruments of a primary flight display:
/// - Centre: aircraft symbol, in front of the sky, ground and pitch ladder
/// - Top: bank angle, marked at 10, 20, 30, 45 and 60 degrees
/// - Left: ground speed (m/s). Right: altitude (m) and vertical speed (m/s, up is positive)
/// - Bottom: heading (degrees)
/// @param estimate State to show. If there is none, every instrument is blank and has a red flag,
/// so that an old value cannot be mistaken for a current one.
void drawHud(Drawing& out, const std::optional<nav_interface::Estimate>& estimate);

}  // namespace grape::nav_display
