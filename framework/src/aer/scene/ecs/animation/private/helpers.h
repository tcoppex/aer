#ifndef AER_SCENE_ECS_ANIMATION_PRIVATE_HELPERS_H_
#define AER_SCENE_ECS_ANIMATION_PRIVATE_HELPERS_H_

#include <memory>
#include <type_traits>
#include <utility>
#include <vector>

#include "entt/entt.hpp"

#include "aer/core/common.h"
#include "aer/scene/ecs/components.h"
#include "aer/scene/ecs/animation_components.h"
#include "aer/scene/animation/skeleton.h"   // Skeleton
#include "aer/scene/animation/nodes.h"      // PoseNode, PoseCache
#include "aer/scene/animation/ik.h"         // GroundQuery

/* -------------------------------------------------------------------------- */

namespace scene {

class Hierarchy;

namespace detail {

using component::Animator;
using component::Skin;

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

// ----------------------------------------------------------------------------
// Lookups by id. The id type selects the animator's list.
// ----------------------------------------------------------------------------

[[nodiscard]] inline std::vector<TwoBoneIK>& ListOf(Animator& a, IKId)      { return a.ik; }
[[nodiscard]] inline std::vector<ChainIK>&   ListOf(Animator& a, ChainIKId) { return a.chain; }
[[nodiscard]] inline std::vector<LookAt>&    ListOf(Animator& a, LookId)    { return a.look; }

template<typename Id>
using RuntimeOf = typename std::remove_reference_t<
  decltype(ListOf(std::declval<Animator&>(), std::declval<Id>()))
>::value_type;

/* First object of `id` in an animator, or nullptr. */
template<typename Id>
[[nodiscard]]
RuntimeOf<Id>* FindById(Animator& animator, Id id) {
  for (auto& item : ListOf(animator, id)) {
    if (item.id == id.index) {
      return &item;
    }
  }
  return nullptr;
}

/* First object of `id` in the instance, or nullptr. */
template<typename Id>
[[nodiscard]]
RuntimeOf<Id>* FindById(entt::registry& reg, entt::entity instance_root, Id id) {
  RuntimeOf<Id>* found = nullptr;
  ForEachAnimator(reg, instance_root, [&](Animator& animator, Skin&) {
    if (!found) {
      found = FindById(animator, id);
    }
  });
  return found;
}

/* Calls fn(item) for every object of `id` in the instance, returns how many. */
template<typename Id, typename Fn>
uint32_t ForEachById(entt::registry& reg, entt::entity instance_root, Id id, Fn&& fn) {
  uint32_t count = 0u;
  ForEachAnimator(reg, instance_root, [&](Animator& animator, Skin&) {
    for (auto& item : ListOf(animator, id)) {
      if (item.id == id.index) {
        fn(item);
        ++count;
      }
    }
  });
  return count;
}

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
// Frame hooks, one group per feature file.
//  Tick*  : advance(), before the pose evaluation.
//  Apply* : postUpdate(), after Hierarchy::update(): reads world transforms,
//           writes local rotations.
// ----------------------------------------------------------------------------

// Graph
void TickTriggers(Animator& animator, float dt);
void UpdateStateMachine(Animator& animator, PoseCache& cache, Skeleton const& skeleton);

// TwoBoneIK
void TickTwoBoneIK(Animator& animator, float dt);
void ApplyTwoBoneIK(Hierarchy& scene, Animator const& animator, Skin const& skin);

// ChainIK
void TickChainIK(Animator& animator, float dt);
void ApplyChainIK(Hierarchy& scene, Animator const& animator, Skin const& skin);

// FootIK
void ApplyFootIK(
  Hierarchy& scene,
  Animator& animator,
  Skin const& skin,
  entt::entity animator_entity,
  GroundQuery const& ground,
  float dt
);
void AlignFeet(Hierarchy& scene, Animator& animator, Skin const& skin);

// LookAt
void TickLookAt(Animator& animator, float dt);
void ApplyLookAt(Hierarchy& scene, Animator& animator, Skin const& skin, float dt);

} // namespace "detail"
} // namespace "scene"

/* -------------------------------------------------------------------------- */

#endif // AER_SCENE_ECS_ANIMATION_PRIVATE_HELPERS_H_