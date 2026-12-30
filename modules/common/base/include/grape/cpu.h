//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <cstddef>

namespace grape {

/// Alignment that keeps independently written data off a shared cache line. Fixed rather than
/// std::hardware_destructive_interference_size, which varies with compiler and flags and so would
/// vary the ABI and shared-memory layouts. 128 bytes is the line size on Apple silicon, and x86
/// prefetches lines in pairs.
inline constexpr std::size_t CACHE_LINE_SIZE = 128;

}  // namespace grape
