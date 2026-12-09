#ifndef AER_WORLD_ANIMATION_SYSTEM_COMPONENTS_H_
#define AER_WORLD_ANIMATION_SYSTEM_COMPONENTS_H_

#include <memory>
#include <vector>

#include "entt/entt.hpp"

#include "aer/core/common.h"
#include "aer/assets/types/skeleton.h"
#include "aer/world/animation/nodes.h"
#include "aer/world/animation/system/modifier.h"

/* -------------------------------------------------------------------------- */

//
// Animation Components
//

namespace ecs::component {

using namespace animation; //

struct Skin {
  enum class SkinningMode : uint32_t {
    Linear         = 0u,
    DualQuaternion = 1u,
  };

  uint32_t skeleton_index{kInvalidIndexU32};      // index Prefab::skeletons
  assets::Skeleton const* skeleton{};                     // same skeleton (valid while the instance lives)
  std::vector<entt::entity> joints{};
  std::vector<mat4> matrices{};                   // Skin palette (identity at the bind pose)

  SkinningMode mode{SkinningMode::Linear};        // Blending technique
  SkinningMode palette_mode{SkinningMode::Linear};
};

// ----------------------------------------------------------------------------

struct MorphWeights {
  std::vector<float> weights{};
  //std::vector<std::string> morph_names{};         // TODO?
};

// ----------------------------------------------------------------------------

struct Animator {
  float speed{1.0f};
  bool finished{false};
  bool playing{false};
  bool resample{false};
  bool driven{false};                             // joints are written by another system (ragdoll)

  assets::Pose pose{};                                    // current pose
  std::unique_ptr<PoseNode> root{};               // current motion (null = none)
  std::shared_ptr<Graph const> graph{};           // shared by the instances using it
  std::vector<float> parameters{};                // values, indexed by ParamId
  StateId state{};                                // current graph state (invalid = manual control)

  std::vector<std::unique_ptr<Modifier>> modifiers{};
};

/* -------------------------------------------------------------------------- */

} // namespace "ecs::component"

#endif // AER_WORLD_ANIMATION_SYSTEM_COMPONENTS_H_