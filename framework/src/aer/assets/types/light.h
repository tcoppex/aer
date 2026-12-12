#ifndef AER_ASSETS_TYPES_LIGHT_H_
#define AER_ASSETS_TYPES_LIGHT_H_

#include "aer/core/math/math.h"

/* -------------------------------------------------------------------------- */

namespace assets {

enum class LightType : uint32_t {
  Directional,
  Point,
  Spot
};

/*
 * KHR_lights_punctual
 * Use glTF units : candela for point and spot, lux for directional, linear color.
 */
struct Light {
  LightType type{LightType::Point};
  vec3 color{1.0f, 1.0f, 1.0f};
  float intensity{1.0f};
  float range{0.0f};
  float inner_cone{0.0f};                           // spot only, radians
  float outer_cone{lina::kPi / 4.0f};               // spot only, radians
};

} // namespace "assets"

/* -------------------------------------------------------------------------- */

#endif // AER_ASSETS_TYPES_LIGHT_H_

