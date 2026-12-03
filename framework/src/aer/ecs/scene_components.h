#ifndef AER_ECS_SCENE_COMPONENTS_H_
#define AER_ECS_SCENE_COMPONENTS_H_

#include <string>

#include "entt/entt.hpp"

#include "aer/core/common.h"
#include "aer/core/transform.h"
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

/* -------------------------------------------------------------------------- */

} // namespace "ecs::component"

#endif // AER_ECS_SCENE_COMPONENTS_H_