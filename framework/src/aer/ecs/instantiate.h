#ifndef AER_ECS_INSTANTIATE_H_
#define AER_ECS_INSTANTIATE_H_

#include "aer/scene/asset_handle.h"
#include "aer/ecs/hierarchy.h"

namespace scene {
struct Prefab;
}

namespace ecs {

/* Returns the instance root, or entt::null on failure.
 * scene_index < 0 selects prefab.default_scene. */
[[nodiscard]]
entt::entity Instantiate(
  Hierarchy&,
  scene::Prefab const&,
  AssetHandle,
  entt::entity parent,
  mat4 const& local,
  int scene_index = -1
);

} // namespace "ecs"

#endif // AER_ECS_INSTANTIATE_H_