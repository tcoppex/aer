#ifndef AER_WORLD_ECS_SCENE_COMPONENTS_H_
#define AER_WORLD_ECS_SCENE_COMPONENTS_H_

#include <string>

#include "entt/entt.hpp"

#include "aer/core/common.h"
#include "aer/core/math/transform.h"
#include "aer/core/math/easing.h"
#include "aer/scene/asset_handle.h"

/* -------------------------------------------------------------------------- */

namespace ecs::component {

/* Hierarchy relationships */
struct Node {
  entt::entity parent{entt::null};

  // siblings
  entt::entity next{entt::null};
  entt::entity prev{entt::null};

  // Children
  entt::entity firstChild{entt::null};
  size_t numChildren{0};
};

// ----------------------------------------------------------------------------

/* Local Transforms */
using ::Transform;

// ----------------------------------------------------------------------------

/* World matrix for the entity */
struct GlobalTransform {
  mat4 worldMatrix{lina::identity};
};

// ----------------------------------------------------------------------------

struct Name {
  std::string name{};
};

// ----------------------------------------------------------------------------

struct Instance {
  AssetHandle asset{};
};

// ----------------------------------------------------------------------------

/* Tag on an instance root whose asset is still being loaded (see Renderer::loadAsync). */
struct Loading {};

// ----------------------------------------------------------------------------

struct Renderable {
  AssetHandle asset{};
  uint32_t mesh_index{};
};

// ----------------------------------------------------------------------------

/* Screen-door control of the renderables of an entity subtree.
 * The nearest ancestor (or the entity itself) holding it applies. */
struct Dissolve {
  float amount{0.0f};     // 0: intact, 1: fully dithered out
};

// ----------------------------------------------------------------------------

/* Animates the Dissolve of the same entity over time (cf. ecs::UpdateDissolveTweens).
 * Removed when finished, along with the Dissolve if it became neutral. */
struct DissolveTween {
  float from{1.0f};
  float to{0.0f};
  float start_time{};
  float duration{0.5f};   // in seconds
  animation::Easing easing{animation::Easing::EaseIn};
};

/* -------------------------------------------------------------------------- */

} // namespace "ecs::component"

#endif // AER_WORLD_ECS_SCENE_COMPONENTS_H_