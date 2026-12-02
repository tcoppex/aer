#ifndef AER_ECS_ANIMATION_COMPONENTS_H_
#define AER_ECS_ANIMATION_COMPONENTS_H_

#include <memory>
#include <vector>

#include "entt/entt.hpp"

#include "aer/core/common.h"
#include "aer/animation/skeleton.h"
#include "aer/animation/ik.h"
#include "aer/animation/nodes.h"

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
  Skeleton const* skeleton{};                     // same skeleton (valid while the instance lives)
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

  Pose pose{};                                    // current pose
  std::unique_ptr<PoseNode> root{};               // current motion (null = none)
  std::shared_ptr<Graph const> graph{};           // shared by the instances using it
  std::vector<float> parameters{};                // values, indexed by ParamId
  StateId state{};                                // current graph state (invalid = manual control)

  std::vector<TwoBoneIK> ik{};                    // (solved after the hierarchy update)
  std::vector<ChainIK> chain{};
  std::optional<FootRig> foot{};
  std::vector<LookAt> look{};
};

/* -------------------------------------------------------------------------- */

} // namespace "ecs::component"

#endif // AER_ECS_ANIMATION_COMPONENTS_H_