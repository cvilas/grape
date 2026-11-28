//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <cstddef>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

#include "grape/splat/splat.h"

namespace grape::splat {

/// Size of one record in a `.splat` file (bytes)
inline constexpr auto SPLAT_RECORD_SIZE = 32U;

/// Splats with positions relative to an origin. The world position of a splat is
/// `origin + position`, so large coordinates (e.g. georeferenced) keep float precision.
struct Scene {
  Vec3d origin;               //!< World position of the frame that splat positions are relative to
  std::vector<Splat> splats;  //!< Splats, positions relative to origin
};

/// Decode the contents of a `.splat` file. See docs/file_formats.md
/// @param data File contents
/// @return Decoded splats, or a description of the error
[[nodiscard]] auto decodeSplat(std::span<const std::byte> data)
    -> std::expected<std::vector<Splat>, std::string>;

/// Decode the contents of a binary PLY point cloud (either byte order) or file produced by 3D
/// gaussian splatting training pipelines (Kerbl et al., 2023). See docs/file_formats.md
/// @note Only the view-independent colour (f_dc_*) is used; higher-order SH (f_rest_*) is ignored
/// @note Point clouds require x/y/z. RGB must be entirely present or absent; incomplete RGB or
/// gaussian-specific attributes are rejected. Points are represented as zero-scale splats with
/// maximum peak opacity.
/// @note The origin is the mean of finite positions, computed in double precision
/// @param data File contents
/// @return Decoded scene, or a description of the error
[[nodiscard]] auto decodePly(std::span<const std::byte> data) -> std::expected<Scene, std::string>;

/// Load splats from file. Format is selected by file extension (`.splat` or `.ply`)
/// @note The origin is zero for `.splat` files. See decodePly() for `.ply`
/// @param path Path to file
/// @return Loaded scene, or a description of the error
[[nodiscard]] auto load(const std::filesystem::path& path) -> std::expected<Scene, std::string>;

}  // namespace grape::splat
