//=================================================================================================
// Copyright (C) 2027 GRAPE Contributors
//=================================================================================================

#pragma once

#include <array>
#include <concepts>
#include <cstddef>
#include <optional>
#include <type_traits>

#include "grape/linalg/frames.h"
#include "grape/linalg/matrix.h"
#include "grape/linalg/quaternion.h"
#include "grape/serdes/concepts.h"

//=================================================================================================
// Serialisation of linalg types with grape::serdes. Frames and points are not encoded: decode into
// the type that was encoded.
//
// Type                              | Encoded as
// ----------------------------------|-----------
// Matrix, Vector                    | Elements, row-major
// Vector3, Displacement, Position   | Coordinates
// Rotation                          | Unit quaternion x, y, z, w (see Rotation::fromQuaternion)
// Transform                         | Rotation, then translation
//
// Quaternion needs no codec, as its members are public.
//=================================================================================================

namespace grape::serdes {

//-------------------------------------------------------------------------------------------------
template <std::size_t NumRows, std::size_t NumColumns, typename Scalar>
struct Codec<linalg::Matrix<NumRows, NumColumns, Scalar>> {
  using Type = linalg::Matrix<NumRows, NumColumns, Scalar>;

  static constexpr auto encode(const Type& mat) -> std::array<Scalar, Type::SIZE> {
    return mat.elements();
  }
  static constexpr auto decode(const std::array<Scalar, Type::SIZE>& elements)
      -> std::optional<Type> {
    auto mat = Type{};
    mat.elements() = elements;
    return mat;
  }
};

//-------------------------------------------------------------------------------------------------
/// Vector3, Displacement and Position
template <typename T>
  requires std::derived_from<T, linalg::detail::TaggedCoordinates<float>> ||
           std::derived_from<T, linalg::detail::TaggedCoordinates<double>>
struct Codec<T> {
  using Coordinates = std::remove_cvref_t<decltype(T{}.coordinates())>;

  static constexpr auto encode(const T& value) -> Coordinates {
    return value.coordinates();
  }
  static constexpr auto decode(const Coordinates& coordinates) -> std::optional<T> {
    return T{ coordinates };
  }
};

//-------------------------------------------------------------------------------------------------
template <typename To, typename From, typename Scalar>
struct Codec<linalg::Rotation<To, From, Scalar>> {
  using Type = linalg::Rotation<To, From, Scalar>;
  using Quaternion = linalg::Quaternion<Scalar>;

  static constexpr auto encode(const Type& rotation) -> Quaternion {
    return normalized(Quaternion::fromMatrix(rotation.matrix()));
  }
  /// @return std::nullopt if the quaternion is not of unit norm: the data is corrupt, or not a
  /// rotation
  static constexpr auto decode(const Quaternion& quat) -> std::optional<Type> {
    constexpr auto TOLERANCE = Scalar{ 1e-3F };
    const auto error = normSquared(quat) - Scalar{ 1 };
    if (!((error < TOLERANCE) && (error > -TOLERANCE))) {  // NaN is rejected
      return std::nullopt;
    }
    return Type::fromQuaternion(quat);
  }
};

//-------------------------------------------------------------------------------------------------
template <typename To, typename From, typename Scalar>
struct Codec<linalg::Transform<To, From, Scalar>> {
  using Type = linalg::Transform<To, From, Scalar>;
  struct Parts {
    linalg::Rotation<To, From, Scalar> rotation;
    linalg::Displacement<To, To, From, Scalar> translation;
  };

  static constexpr auto encode(const Type& transform) -> Parts {
    return { .rotation = transform.rotation(), .translation = transform.translation() };
  }
  static constexpr auto decode(const Parts& parts) -> std::optional<Type> {
    return Type{ parts.rotation, parts.translation };
  }
};

}  // namespace grape::serdes
