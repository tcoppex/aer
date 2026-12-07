#ifndef AER_WORLD_ECS_LIGHT_COMPONENTS_H_
#define AER_WORLD_ECS_LIGHT_COMPONENTS_H_

#include "aer/core/common.h"

/* -------------------------------------------------------------------------- */

namespace ecs::component {

/* Punctual light.
 * Its position and orientation come from the entity's GlobalTransform, it
 * shines along its local -Z axis (glTF convention). */
struct Light {
  // (must match LIGHT_TYPE_* of shaders/shared/lighting/interop.h)
  enum class Type : uint32_t {
    Directional = 0,
    Point       = 1,
    Spot        = 2,
  };

  Type type{Type::Point};
  vec3 color{1.0f, 1.0f, 1.0f};         // linear RGB
  float intensity{1.0f};                // candela (point, spot) or lux (directional)
  float range{0.0f};                    // influence radius, <= 0 to derive it from the intensity
  float inner_cone{0.0f};               // spot only, radians
  float outer_cone{lina::kPi / 4.0f};   // spot only, radians
  bool enabled{true};
  bool cast_shadows{false};             // (reserved)
};

} // namespace "ecs::component"

/* -------------------------------------------------------------------------- */

#endif // AER_WORLD_ECS_LIGHT_COMPONENTS_H_