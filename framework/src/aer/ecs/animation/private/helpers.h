#ifndef AER_ECS_ANIMATION_PRIVATE_HELPERS_H_
#define AER_ECS_ANIMATION_PRIVATE_HELPERS_H_

#include <memory>
#include <type_traits>
#include <utility>
#include <vector>

#include "entt/entt.hpp"

#include "aer/core/common.h"
#include "aer/animation/skeleton.h"   // Skeleton
#include "aer/animation/nodes.h"      // PoseNode, PoseCache
#include "aer/animation/ik.h"         // CollisionQuery

#include "aer/ecs/scene_components.h"
#include "aer/ecs/animation/animation_components.h"

/* -------------------------------------------------------------------------- */

namespace ecs {

class Hierarchy;

namespace detail {

using component::Animator;
using component::Skin;
using namespace animation;

// ----------------------------------------------------------------------------
// Shared helpers
// ----------------------------------------------------------------------------

[[nodiscard]]
bool IsInstanceRoot(entt::registry const& reg, entt::entity e);

[[nodiscard]]
entt::entity FindInstanceRoot(entt::registry const& reg, entt::entity e);

[[nodiscard]]
entt::entity JointEntity(entt::registry const& reg, Skin const& skin, uint32_t joint);

struct WorldJoint {
  vec3 position{};
  quat rotation{lina::identity};
};

[[nodiscard]]
bool ReadWorld(entt::registry const& reg, entt::entity e, WorldJoint& out);

[[nodiscard]]
quat ParentWorldRotation(entt::registry const& reg, entt::entity e);

[[nodiscard]]
quat WorldDeltaToLocal(quat const& parent_world, quat const& delta, quat const& world);

[[nodiscard]]
uint32_t ParentOf(Skeleton const& skeleton, uint32_t joint);

/* Calls fn(Animator&, Skin&) for the animators of an instance subtree. */
template<typename Fn>
void ForEachAnimator(entt::registry& reg, entt::entity instance_root, Fn&& fn) {
  std::vector<entt::entity> stack{instance_root};
  while (!stack.empty()) {
    auto const e = stack.back();
    stack.pop_back();

    auto* animator = reg.try_get<Animator>(e);
    auto* skin     = reg.try_get<Skin>(e);
    if (animator && skin) {
      fn(*animator, *skin);
    }

    for (auto c = reg.get<component::Node>(e).firstChild; c != entt::null; c = reg.get<component::Node>(c).next) {
      if (!reg.all_of<component::Instance>(c)) {
        stack.push_back(c);
      }
    }
  }
}

void AddModifier(Animator& animator, std::unique_ptr<Modifier> modifier);

// ----------------------------------------------------------------------------
// Motion start, shared by the playback controls (core) and the graph.
// ----------------------------------------------------------------------------

/* Make `motion` the root of the animator, cross-fading from the pose on screen. */
void StartMotion(
  Animator& animator,
  PoseCache& cache,
  std::unique_ptr<PoseNode> motion,
  float fade_duration
);

void StartClip(
  Animator& animator,
  PoseCache& cache,
  Skeleton const& skeleton,
  uint32_t clip,
  bool loop,
  float fade_duration
);

// ----------------------------------------------------------------------------
// Frame hook(s).
//  Tick*  : advance(), before the pose evaluation.
//  Apply* : postUpdate(), after Hierarchy::update(): reads world transforms,
//           writes local rotations.
// ----------------------------------------------------------------------------

// Graph
void TickTriggers(Animator& animator, float dt);
void UpdateStateMachine(Animator& animator, PoseCache& cache, Skeleton const& skeleton);

} // namespace "detail"
} // namespace "ecs"

/* -------------------------------------------------------------------------- */

#endif // AER_ECS_ANIMATION_PRIVATE_HELPERS_H_