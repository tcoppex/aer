#ifndef AER_WORLD_ECS_DISSOLVE_H_
#define AER_WORLD_ECS_DISSOLVE_H_

#include "aer/world/ecs/hierarchy.h"

namespace assets {
struct Prefab;
}

namespace ecs {

void AddDissolveTween(
  Hierarchy& scene,
  entt::entity e,
  float start_time,
  float duration
);

void UpdateDissolveTweens(Hierarchy& scene, float time);

} // namespace "ecs"

#endif // AER_WORLD_ECS_DISSOLVE_H_