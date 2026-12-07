#ifndef AER_CORE_MATH_TRANSFORM_H_
#define AER_CORE_MATH_TRANSFORM_H_

#include "aer/core/math/math.h"

/* -------------------------------------------------------------------------- */

struct Transform {
  vec3 translation{};
  quat rotation{lina::identity};
  vec3 scale{1.0f, 1.0f, 1.0f};

  [[nodiscard]]
  mat4 toLocalMatrix() const noexcept {
    return lina::transform_matrix(translation, rotation, scale);
  }

  [[nodiscard]]
  static
  Transform Blend(
    Transform const& a,
    Transform const& b,
    float t
  ) {
    return Transform{
      .translation = lina::lerp(a.translation, b.translation, t),
      .rotation    = lina::qlerp(a.rotation, b.rotation, t),
      .scale       = lina::lerp(a.scale, b.scale, t),
    };
  }
};

// struct PackedTransform {
//   vec3 translation{};
//   float scale{1.0f};
//   quat rotation{lina::identity};
//   [[nodiscard]]
//   mat4 toLocalMatrix() const noexcept {
//     return lina::transform_matrix(translation, rotation, vec3(scale));
//   }
// };

/* -------------------------------------------------------------------------- */

#endif // AER_CORE_MATH_TRANSFORM_H_
