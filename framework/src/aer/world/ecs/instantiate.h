#ifndef AER_WORLD_ECS_INSTANTIATE_H_
#define AER_WORLD_ECS_INSTANTIATE_H_

#include "aer/scene/asset_handle.h"
#include "aer/world/ecs/hierarchy.h"

namespace assets {
struct Prefab;
}

namespace ecs {

/* Returns the instance root, or entt::null on failure.
 * scene_index < 0 selects prefab.default_scene. */
[[nodiscard]]
entt::entity Instantiate(
  Hierarchy&,
  assets::Prefab const&,
  AssetHandle,
  entt::entity parent,
  mat4 const& local,
  int scene_index = -1
);

/* Populate an existing entity with the prefab nodes and mark it as an instance
 * of `asset` (replacing any previous Instance component, e.g. a loading placeholder).
 * Returns false on failure, in which case the entity is left untouched. */
[[nodiscard]]
bool InstantiateInto(
  Hierarchy&,
  assets::Prefab const&,
  AssetHandle,
  entt::entity instance_root,
  int scene_index = -1
);

void AddDissolveTween(
  Hierarchy& scene,
  entt::entity e,
  float start_time,
  float duration
);

void UpdateDissolveTweens(Hierarchy& scene, float time);

} // namespace "ecs"

#endif // AER_WORLD_ECS_INSTANTIATE_H_