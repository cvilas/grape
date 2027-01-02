//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/font/roboto_mono.h"

#include <array>
#include <span>

namespace {
constexpr auto FONT_DATA = std::to_array<unsigned char>({
#embed "./roboto-mono/RobotoMono-VariableFont_wght.ttf"
});
}  // namespace

namespace grape::font {

auto robotoMono() noexcept -> std::span<const unsigned char> {
  return FONT_DATA;
}

}  // namespace grape::font
