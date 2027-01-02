//=================================================================================================
// Copyright (C) 2027 GRAPE Contributors
//=================================================================================================

#pragma once

#include <span>

namespace grape::font {

/// Height of capital letters and digits, relative to the font size
constexpr auto ROBOTO_MONO_CAPITAL_HEIGHT = 0.711;

/// Distance from one character to the next, relative to the font size
constexpr auto ROBOTO_MONO_ADVANCE = 0.6;

/// Selects the medium weight, as a face index for FreeType (and SDL_ttf)
constexpr auto ROBOTO_MONO_MEDIUM = 0x5'0000;

/// @return Contents of the font file (TrueType, variable weight)
[[nodiscard]] auto robotoMono() noexcept -> std::span<const unsigned char>;

}  // namespace grape::font
