#ifndef AER_ASSETS_PREFAB_H_
#define AER_ASSETS_PREFAB_H_

#include <string>
#include <vector>

#include "aer/core/math/transform.h"
#include "aer/world/animation/skeleton.h" //

namespace assets {

/* -------------------------------------------------------------------------- */

struct PrefabNode {
  uint32_t parent_index{kInvalidIndexU32};
  uint32_t mesh_index{kInvalidIndexU32};
  uint32_t skin_index{kInvalidIndexU32};            // in Prefab::skeletons
  uint32_t source_node{kInvalidIndexU32};           // glTF node index (appears once per scene using it)

  Transform transform{};
  std::string name{};

  // (use component::MorphTarget directly?)
  std::vector<float> morph_weights{};               // default morph target weights (empty = none)
};

// ----------------------------------------------------------------------------

struct Prefab {
  std::vector<PrefabNode> nodes{};
  std::vector<std::vector<uint32_t>> scenes{};      // root node ids per glTF scene
  uint32_t default_scene{0u};

  // One per glTF skin with the clips driving them.
  // (host only, immutable and shared by every instance of the asset)
  std::vector<animation::Skeleton> skeletons{};
};

/* -------------------------------------------------------------------------- */

} // namespace "assets"

#endif // AER_ASSETS_PREFAB_H_
