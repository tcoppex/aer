#ifndef AER_WORLD_EFFECTS_DISSOLVE_TWEEN_H_
#define AER_WORLD_EFFECTS_DISSOLVE_TWEEN_H_

#include "aer/world/ecs/hierarchy.h"

namespace assets {
struct Prefab;
}

/* -------------------------------------------------------------------------- */

namespace ecs {

namespace component {

/* Animates the Dissolve of the same entity over time (cf. ecs::UpdateDissolveTweens).
 * Removed when finished, along with the Dissolve if it became neutral. */
struct DissolveTween {
  float from{1.0f};
  float to{0.0f};
  float start_time{};
  float duration{0.5f};   // in seconds
  Easing easing{Easing::EaseIn};
};

} // namespace "component"

// ----------------------------------------------------------------------------

void AddDissolveTween(
  Hierarchy& scene,
  entt::entity e,
  float start_time,
  float duration
);

void UpdateDissolveTweens(Hierarchy& scene, float time);

} // namespace "ecs"

/* -------------------------------------------------------------------------- */

#endif // AER_WORLD_EFFECTS_DISSOLVE_TWEEN_H_