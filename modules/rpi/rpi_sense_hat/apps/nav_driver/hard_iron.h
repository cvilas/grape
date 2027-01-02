//=================================================================================================
// Copyright (C) 2027 GRAPE Contributors
//=================================================================================================

#pragma once

#include <optional>

#include "conversions.h"
#include "grape/linalg/matrix.h"

namespace grape::rpi::sense_hat {

constexpr auto TESLA_TO_MICROTESLA = 1e6;

//=================================================================================================
/// Estimates the hard-iron offset: the constant magnetic field of the board itself.
///
/// As the board turns, Earth's field m - o has constant strength r, so the measurements m lie on a
/// sphere centred on the offset o. Expanding |m - o|² = r² gives an equation linear in the unknowns
/// o and c = r² - |o|², solved here by least squares:
///
///   2 m·o + c = |m|²
///
/// Every sample contributes, so the board need not point exactly along each axis.
class HardIronFit {
public:
  /// Adds a measurement (T)
  constexpr void update(const BodyVector& field) {
    const auto mag = field.coordinates() * TESLA_TO_MICROTESLA;  // keeps the equations well scaled
    const auto row = linalg::Vector<4>{ 2. * mag(0), 2. * mag(1), 2. * mag(2), 1. };
    lhs_ = lhs_ + row * linalg::transpose(row);
    rhs_ = rhs_ + row * ((mag(0) * mag(0)) + (mag(1) * mag(1)) + (mag(2) * mag(2)));
  }

  /// @return Offset (T), or std::nullopt if the measurements do not determine one. Sensor noise
  /// hides that case: the offset of a board that was not turned is meaningless.
  [[nodiscard]] constexpr auto offset() const -> std::optional<BodyVector> {
    const auto lhs_inverse = linalg::inverse(lhs_);
    if (!lhs_inverse) {
      return std::nullopt;
    }
    const auto solution = *lhs_inverse * rhs_;
    return BodyVector{ solution(0), solution(1), solution(2) } / TESLA_TO_MICROTESLA;
  }

private:
  // Normal equations, lhs * (o, c) = rhs
  linalg::Matrix<4, 4> lhs_;
  linalg::Vector<4> rhs_;
};

}  // namespace grape::rpi::sense_hat
