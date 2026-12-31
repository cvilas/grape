//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "grape/splat/math.h"

namespace grape::splat {

//=================================================================================================
/// 8-bit per channel colour. RGB are display (sRGB) values; alpha is opacity.
struct Rgba {
  std::uint8_t r{ 0 };
  std::uint8_t g{ 0 };
  std::uint8_t b{ 0 };
  std::uint8_t a{ 0 };

  constexpr auto operator==(const Rgba&) const -> bool = default;
};

//=================================================================================================
/// A 3D gaussian or point: a soft, coloured, semi-transparent primitive. A scene is a list of
/// these, typically between 100 thousand and a few million. See docs/gaussian_splatting.md.
///
/// For positive scales, the gaussian is G(p) = exp(-½·(p - μ)ᵀ·Σ⁻¹·(p - μ)) scaled by an
/// opacity, where μ is `position` and Σ is the 3x3 covariance matrix (see covariance()). G is 1 at
/// the centre and falls off smoothly, faster along the short axes of the ellipsoid.
///
/// The covariance is not stored directly. Instead, it is defined by `scale` and `rotation`:
/// Σ = R·S·Sᵀ·Rᵀ, where R is the rotation matrix of `rotation` and S = diag(`scale`). These are
/// intuitive (an ellipsoid's size and orientation) and always yield a valid covariance.
/// A point has zero scale and covariance.
///
/// Only the view-independent colour is represented. Full gaussian splatting scenes also store
/// colour that changes with viewing direction (spherical harmonics), for shiny surfaces.
struct Splat {
  Vec3 position;  //!< Centre μ (metres)
  Vec3 scale;     //!< Standard deviation along each axis (metres); zero represents a point
  Quat rotation;  //!< Orientation of the local axes (unit quaternion)
  Rgba color;     //!< Colour, and opacity at the centre (alpha)
};

//=================================================================================================
/// Upper triangle of a symmetric 3x3 covariance matrix: {xx, xy, xz, yy, yz, zz}
///
/// The covariance generalises variance (σ²) to 3D. Diagonal terms are the variances along x, y and
/// z; off-diagonal terms say how much the ellipsoid is tilted between those axes.
using Covariance = std::array<float, 6>;  // NOLINT(cppcoreguidelines-avoid-magic-numbers)

/// @return 3D covariance matrix Σ = R·S·Sᵀ·Rᵀ of the gaussian
[[nodiscard]] constexpr auto covariance(const Splat& splat) -> Covariance {
  // Σ = R·S·Sᵀ·Rᵀ = M·Mᵀ, with M = R·S.
  //
  // Read right to left, this says: start with a unit sphere, stretch it along the local axes by
  // the standard deviations in S, then rotate it by R. The product of a matrix with its own
  // transpose is always symmetric and positive semi-definite, which is exactly what a covariance
  // must be. That is why splats store (scale, rotation) rather than Σ directly.
  auto mat = rotationOf(splat.rotation);
  for (auto col = 0UZ; col < 3UZ; ++col) {
    for (auto row = 0UZ; row < 3UZ; ++row) {
      mat(row, col) *= splat.scale(col);  // S is diagonal, so R·S scales the columns of R
    }
  }
  const auto sigma = mat * linalg::transpose(mat);
  return { sigma(0, 0), sigma(0, 1), sigma(0, 2), sigma(1, 1), sigma(1, 2), sigma(2, 2) };
}

/// @return true if the scene is a point cloud: every splat has zero scale
[[nodiscard]] constexpr auto isPointCloud(std::span<const Splat> splats) -> bool {
  return std::ranges::all_of(splats, [](const Splat& splat) { return splat.scale == Vec3{}; });
}

//=================================================================================================
/// A bounding sphere
struct Sphere {
  Vec3 center;
  float radius{ 0.F };
};

/// Compute a bounding sphere for the main subject of a scene.
///
/// Captured scenes usually contain a sparse cloud of far-away 'background' gaussians. A
/// conventional bounding sphere would therefore be too large to frame the subject. Instead, the
/// centre is the per-axis median of positions and the radius is the median distance from it.
/// @param positions Splat centres. Must be finite.
/// @return Bounding sphere. Zero radius for empty scenes.
[[nodiscard]] auto computeBounds(std::span<const Vec3> positions) -> Sphere;

}  // namespace grape::splat
