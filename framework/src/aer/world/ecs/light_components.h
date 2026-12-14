#ifndef AER_WORLD_ECS_LIGHT_COMPONENTS_H_
#define AER_WORLD_ECS_LIGHT_COMPONENTS_H_

#include "aer/core/common.h"
#include "aer/assets/types/light.h"

/* -------------------------------------------------------------------------- */

namespace ecs::component {

/* Punctual light
 *
 * Its position and orientation come from the entity's GlobalTransform,
 * it shines along its local -Z axis (glTF convention).
 */
struct Light : assets::Light {
  bool enabled{true};
  bool cast_shadows{false};             // (reserved)

  explicit
  Light(assets::Light const& base)
    : assets::Light(base)
  {}

  explicit
  Light(assets::Light&& base)
    : assets::Light(std::move(base))
  {}
};

} // namespace "ecs::component"

/* -------------------------------------------------------------------------- */

#endif // AER_WORLD_ECS_LIGHT_COMPONENTS_H_