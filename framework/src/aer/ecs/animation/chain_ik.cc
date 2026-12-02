#include "aer/ecs/animation/animation_system.h"

#include <algorithm>
#include <optional>

#include "aer/animation/ik.h"
#include "aer/ecs/hierarchy.h"
#include "aer/ecs/animation/animation_components.h"
#include "aer/ecs/animation/private/helpers.h"

/* -------------------------------------------------------------------------- */

namespace ecs {

using namespace detail;
using namespace animation;

namespace {

[[nodiscard]]
std::vector<FABRIKLimit> ResolveChainLimits(
  std::span<AnimationSystem::ChainLimitDesc const> descs,
  size_t bones
) {
  std::vector<FABRIKLimit> limits{};
  if (descs.empty()) {
    return limits;
  }
  limits.resize(bones);
  for (size_t i = 0u; i < std::min(bones, descs.size()); ++i) {
    limits[i].max_angle = lina::radians(std::clamp(descs[i].max_angle, 0.0f, 180.0f));
    limits[i].hinge = descs[i].hinge;
  }
  return limits;
}

[[nodiscard]]
std::optional<ChainIK> ResolveChainIK(
  Skeleton const& skeleton,
  AnimationSystem::ChainIKDesc const& desc
) {
  uint32_t const end = skeleton.findJoint(std::string{desc.end});
  if (end == kInvalidIndexU32) {
    return std::nullopt;
  }

  uint32_t const bones = std::max(desc.length, 2u);
  std::vector<uint32_t> joints{end};
  for (uint32_t i = 0u; i < bones; ++i) {
    auto const parent = ParentOf(skeleton, joints.back());
    if (parent == kInvalidIndexU32) {
      LOGW("[Animation] chain IK: \"{}\" has fewer than {} bone(s) above it.", desc.end, bones);
      return std::nullopt;
    }
    joints.push_back(parent);
  }
  std::ranges::reverse(joints);

  ChainIK chain{};
  chain.joints = std::move(joints);
  chain.blend.set(std::clamp(desc.weight, 0.0f, 1.0f), 0.0f);  // no fade
  chain.params.max_iterations = std::clamp(desc.params.max_iterations, 1u, 64u);
  chain.params.tolerance = std::max(desc.params.tolerance, 1.0e-5f);
  chain.limits = ResolveChainLimits(desc.limits, bones);
  return chain;
}

} // namespace


/* -------------------------------------------------------------------------- */

namespace detail {

void TickChainIK(Animator& animator, float dt) {
  for (auto& chain : animator.chain) {
    chain.blend.step(dt);
  }
}

/* Solve the chains of an animator with FABRIK, runs after ApplyTwoBoneIK.
 * Joints are rotated root to tip: each one gets its own solved world rotation
 * (delta * original world rotation) expressed in the space of its current parent. */
void ApplyChainIK(Hierarchy& scene, Animator const& animator, Skin const& skin) {
  auto& reg = scene.registry;

  std::vector<entt::entity> entities{};
  std::vector<vec3> from{};
  std::vector<vec3> to{};
  std::vector<quat> rotations{};
  std::vector<quat> deltas{};

  for (auto const& chain : animator.chain) {
    size_t const n = chain.joints.size();
    if ((chain.blend.applied <= 0.0f) || (n < 2u)) {
      continue;
    }

    entities.clear();
    from.clear();
    rotations.clear();

    bool valid = true;
    for (auto const joint : chain.joints) {
      auto const e = JointEntity(reg, skin, joint);
      WorldJoint world{};
      if (!ReadWorld(reg, e, world) || !reg.all_of<component::Transform>(e)) {
        valid = false;
        break;
      }
      entities.push_back(e);
      from.push_back(world.position);
      rotations.push_back(world.rotation);
    }
    if (!valid) {
      continue;
    }

    to = from;
    std::optional<vec3> const pole = chain.use_pole
                                   ? std::optional<vec3>{chain.pole}
                                   : std::nullopt;
    (void)SolveFABRIK(to, chain.target, chain.params, pole, chain.limits);

    deltas.assign(n, quat{lina::identity});
    ComputeChainDeltas(from, to, deltas);

    float const w = std::min(chain.blend.applied, 1.0f);

    // The end joint has no bone: it keeps its local rotation.
    for (size_t i = 0u; i + 1u < n; ++i) {
      auto& transform = reg.get<component::Transform>(entities[i]);

      quat parent_rotation{lina::identity};
      if (auto const parent = reg.get<component::Node>(entities[i]).parent; parent != entt::null) {
        WorldJoint p{};
        if (ReadWorld(reg, parent, p)) {
          parent_rotation = p.rotation;
        }
      }

      quat const solved = WorldDeltaToLocal(
        ParentWorldRotation(reg, entities[i]), deltas[i], rotations[i]
      );
      transform.rotation = (w >= 1.0f)
                         ? solved
                         : lina::qlerp(transform.rotation, solved, w);
      scene.updateSubtree(entities[i]);
    }
  }
}

} // namespace "detail"

/* -------------------------------------------------------------------------- */

ChainIKId AnimationSystem::addChainIK(entt::entity instance_root, ChainIKDesc const& desc) {
  auto* reg = registryFor(instance_root, __FUNCTION__);
  if (!reg) {
    return {};
  }

  ChainIKId const id{next_chain_id_};
  uint32_t added_count = 0u;

  ForEachAnimator(*reg, instance_root, [&](Animator& animator, Skin& skin) {
    if (!skin.skeleton) {
      return;
    }
    auto chain = ResolveChainIK(*skin.skeleton, desc);
    if (!chain || std::ranges::any_of(chain->joints, [&](uint32_t j) {
          return j >= skin.joints.size();
        })) {
      return;
    }
    chain->id = id.index;

    // start on the current end position.
    WorldJoint end{};
    if (ReadWorld(*reg, JointEntity(*reg, skin, chain->joints.back()), end)) {
      chain->target = end.position;
    }

    // the pole starts on a middle joint, which keeps the animated bend.
    WorldJoint mid{};
    if (ReadWorld(*reg, JointEntity(*reg, skin, chain->joints[chain->joints.size() / 2u]), mid)) {
      chain->pole = mid.position;
    }

    animator.chain.push_back(std::move(*chain));
    ++added_count;
  });

  if (added_count == 0u) {
    LOGW("[Animation] no chain IK ending at \"{}\" in this instance.", desc.end);
    return {};
  }
  ++next_chain_id_;
  return id;
}

// ----------------------------------------------------------------------------

bool AnimationSystem::removeChainIK(entt::entity instance_root, ChainIKId id) {
  auto* reg = registryFor(instance_root, __FUNCTION__);
  if (!reg) {
    return false;
  }
  uint32_t removed_count = 0u;
  ForEachAnimator(*reg, instance_root, [&](Animator& animator, Skin&) {
    auto const count = std::erase_if(animator.chain, [&](auto const& chain) {
      return chain.id == id.index;
    });
    if (count > 0u) {
      removed_count += static_cast<uint32_t>(count);
      animator.resample = true;
    }
  });
  return removed_count > 0u;
}

// ----------------------------------------------------------------------------

bool AnimationSystem::setChainIKTarget(
  entt::entity instance_root,
  ChainIKId id,
  vec3 const& world_position
) {
  auto* reg = registryFor(instance_root, __FUNCTION__);
  if (!reg) {
    return false;
  }
  return ForEachById(*reg, instance_root, id, [&](ChainIK& chain) {
    chain.target = world_position;
  }) > 0u;
}

// ----------------------------------------------------------------------------

vec3 AnimationSystem::chainIKTarget(entt::entity instance_root, ChainIKId id) const {
  auto* reg = registryFor(instance_root);
  auto const* chain = reg ? FindById(*reg, instance_root, id) : nullptr;
  return chain ? chain->target : vec3{};
}

// ----------------------------------------------------------------------------

bool AnimationSystem::setChainIKWeight(
  entt::entity instance_root,
  ChainIKId id,
  float weight,
  float blend_seconds
) {
  auto* reg = registryFor(instance_root, __FUNCTION__);
  if (!reg) {
    return false;
  }
  float const target = std::clamp(weight, 0.0f, 1.0f);
  return ForEachById(*reg, instance_root, id, [&](ChainIK& chain) {
    chain.blend.set(target, blend_seconds);
  }) > 0u;
}

// ----------------------------------------------------------------------------

float AnimationSystem::chainIKWeight(entt::entity instance_root, ChainIKId id) const {
  auto* reg = registryFor(instance_root);
  auto const* chain = reg ? FindById(*reg, instance_root, id) : nullptr;
  return chain ? chain->blend.applied : 0.0f;
}

// ----------------------------------------------------------------------------

bool AnimationSystem::setChainIKPole(
  entt::entity instance_root,
  ChainIKId id,
  vec3 const& world_position
) {
  auto* reg = registryFor(instance_root, __FUNCTION__);
  if (!reg) {
    return false;
  }
  return ForEachById(*reg, instance_root, id, [&](ChainIK& chain) {
    chain.pole = world_position;
    chain.use_pole = true;
  }) > 0u;
}

// ----------------------------------------------------------------------------

bool AnimationSystem::clearChainIKPole(entt::entity instance_root, ChainIKId id) {
  auto* reg = registryFor(instance_root, __FUNCTION__);
  if (!reg) {
    return false;
  }
  return ForEachById(*reg, instance_root, id, [&](ChainIK& chain) {
    chain.use_pole = false;
  }) > 0u;
}

// ----------------------------------------------------------------------------

bool AnimationSystem::setChainIKLimits(
  entt::entity instance_root,
  ChainIKId id,
  std::vector<ChainLimitDesc> const& limits
) {
  auto* reg = registryFor(instance_root, __FUNCTION__);
  if (!reg) {
    return false;
  }
  return ForEachById(*reg, instance_root, id, [&](ChainIK& chain) {
    chain.limits = ResolveChainLimits(limits, chain.joints.size() - 1u);
  }) > 0u;
}

} // namespace "ecs"

/* -------------------------------------------------------------------------- */
