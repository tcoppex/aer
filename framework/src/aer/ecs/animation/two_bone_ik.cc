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
std::optional<TwoBoneIK> ResolveTwoBoneIK(
  Skeleton const& skeleton,
  AnimationSystem::TwoBoneIKDesc const& desc
) {
  auto parent_of = [&](uint32_t j) { return ParentOf(skeleton, j); };

  uint32_t const end = skeleton.findJoint(std::string{desc.end});
  if (end == kInvalidIndexU32) {
    return std::nullopt;
  }
  uint32_t const mid = desc.mid.empty() ? parent_of(end)
                                        : skeleton.findJoint(std::string{desc.mid});
  if (mid == kInvalidIndexU32) {
    return std::nullopt;
  }
  uint32_t const root = desc.root.empty() ? parent_of(mid)
                                          : skeleton.findJoint(std::string{desc.root});
  if (root == kInvalidIndexU32) {
    return std::nullopt;
  }

  if ((parent_of(end) != mid) || (parent_of(mid) != root)) {
    LOGW("[Animation] IK: \"{}\" is not a direct two-bone chain.", desc.end);
    return std::nullopt;
  }
  return TwoBoneIK{ .root = root, .mid = mid, .end = end };
}

} // namespace

/* -------------------------------------------------------------------------- */

namespace detail {

void TickTwoBoneIK(Animator& animator, float dt) {
  for (auto& chain : animator.ik) {
    chain.blend.step(dt);
  }
}

void ApplyTwoBoneIK(Hierarchy& scene, Animator const& animator, Skin const& skin) {
  auto& reg = scene.registry;

  for (auto const& chain : animator.ik) {
    if (chain.blend.applied <= 0.0f) {
      continue;
    }

    auto const e_root = JointEntity(reg, skin, chain.root);
    auto const e_mid  = JointEntity(reg, skin, chain.mid);
    auto const e_end  = JointEntity(reg, skin, chain.end);

    WorldJoint root{}, mid{}, end{};
    if (!ReadWorld(reg, e_root, root)
     || !ReadWorld(reg, e_mid, mid)
     || !ReadWorld(reg, e_end, end)) {
      continue;
    }

    auto* t_root = reg.try_get<component::Transform>(e_root);
    auto* t_mid  = reg.try_get<component::Transform>(e_mid);
    if (!t_root || !t_mid) {
      continue;
    }

    quat parent_rotation{lina::identity};
    if (auto const parent = reg.get<component::Node>(e_root).parent; parent != entt::null) {
      WorldJoint p{};
      if (ReadWorld(reg, parent, p)) {
        parent_rotation = p.rotation;
      }
    }

    std::optional<vec3> const pole = chain.use_pole ? std::optional<vec3>{chain.pole}
                                                    : std::nullopt;
    auto const ik = SolveTwoBoneIK(
      root.position, mid.position, end.position, chain.target, pole
    );

    // World deltas back to local rotations.
    quat const root_ik = WorldDeltaToLocal(ParentWorldRotation(reg, e_root), ik.root, root.rotation);
    quat const mid_ik  = WorldDeltaToLocal(root.rotation, ik.mid, mid.rotation);

    float const w = std::min(chain.blend.applied, 1.0f);
    t_root->rotation = (w >= 1.0f) ? root_ik : lina::qlerp(t_root->rotation, root_ik, w);
    t_mid->rotation  = (w >= 1.0f) ? mid_ik  : lina::qlerp(t_mid->rotation,  mid_ik,  w);

    scene.updateSubtree(e_root);
  }
}

} // namespace "detail"

/* -------------------------------------------------------------------------- */

IKId AnimationSystem::addTwoBoneIK(entt::entity instance_root, TwoBoneIKDesc const& desc) {
  auto* reg = registryFor(instance_root, __FUNCTION__);
  if (!reg) {
    return {};
  }

  IKId const id{next_ik_id_};
  uint32_t added_count = 0u;

  ForEachAnimator(*reg, instance_root, [&](Animator& animator, Skin& skin) {
    if (!skin.skeleton) {
      return;
    }
    auto chain = ResolveTwoBoneIK(*skin.skeleton, desc);
    if (!chain || (std::max({chain->root, chain->mid, chain->end}) >= skin.joints.size())) {
      return;
    }

    chain->id = id.index;
    chain->blend.set(std::clamp(desc.weight, 0.0f, 1.0f), 0.0f); // no fade

    // start on the current end position.
    WorldJoint end{};
    if (ReadWorld(*reg, JointEntity(*reg, skin, chain->end), end)) {
      chain->target = end.position;
    }

    // the pole starts on the mid joint, which keeps the animated bend plane.
    WorldJoint mid{};
    if (ReadWorld(*reg, JointEntity(*reg, skin, chain->mid), mid)) {
      chain->pole = mid.position;
    }

    animator.ik.push_back(*chain);
    ++added_count;
  });

  if (added_count == 0u) {
    LOGW("[Animation] no IK chain ending at \"{}\" in this instance.", desc.end);
    return {};
  }
  ++next_ik_id_;

  return id;
}

// ----------------------------------------------------------------------------

bool AnimationSystem::removeIK(entt::entity instance_root, IKId id) {
  auto* reg = registryFor(instance_root, __FUNCTION__);
  if (!reg) {
    return false;
  }

  uint32_t removed_count = 0u;
  ForEachAnimator(*reg, instance_root, [&](Animator& animator, Skin&) {
    auto const count = std::erase_if(animator.ik, [&](auto const& chain) {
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

bool AnimationSystem::setIKTarget(entt::entity instance_root, IKId id, vec3 const& world_position) {
  auto* reg = registryFor(instance_root, __FUNCTION__);
  if (!reg) {
    return false;
  }
  return ForEachById(*reg, instance_root, id, [&](TwoBoneIK& chain) {
    chain.target = world_position;
  }) > 0u;
}

// ----------------------------------------------------------------------------

vec3 AnimationSystem::ikTarget(entt::entity instance_root, IKId id) const {
  auto* reg = registryFor(instance_root);
  auto const* chain = reg ? FindById(*reg, instance_root, id) : nullptr;
  return chain ? chain->target : vec3{};
}

// ----------------------------------------------------------------------------

bool AnimationSystem::setIKWeight(
  entt::entity instance_root,
  IKId id,
  float weight,
  float blend_seconds
) {
  auto* reg = registryFor(instance_root, __FUNCTION__);
  if (!reg) {
    return false;
  }
  float const target = std::clamp(weight, 0.0f, 1.0f);
  return ForEachById(*reg, instance_root, id, [&](TwoBoneIK& chain) {
    chain.blend.set(target, blend_seconds);
  }) > 0u;
}

// ----------------------------------------------------------------------------

float AnimationSystem::ikWeight(entt::entity instance_root, IKId id) const {
  auto* reg = registryFor(instance_root);
  auto const* chain = reg ? FindById(*reg, instance_root, id) : nullptr;
  return chain ? chain->blend.applied : 0.0f;
}

// ----------------------------------------------------------------------------

bool AnimationSystem::setIKPole(entt::entity instance_root, IKId id, vec3 const& world_position) {
  auto* reg = registryFor(instance_root, __FUNCTION__);
  if (!reg) {
    return false;
  }
  return ForEachById(*reg, instance_root, id, [&](TwoBoneIK& chain) {
    chain.pole = world_position;
    chain.use_pole = true;
  }) > 0u;
}

// ----------------------------------------------------------------------------

vec3 AnimationSystem::ikPole(entt::entity instance_root, IKId id) const {
  auto* reg = registryFor(instance_root);
  auto const* chain = reg ? FindById(*reg, instance_root, id) : nullptr;
  return chain ? chain->pole : vec3{};
}

// ----------------------------------------------------------------------------

bool AnimationSystem::clearIKPole(entt::entity instance_root, IKId id) {
  auto* reg = registryFor(instance_root, __FUNCTION__);
  if (!reg) {
    return false;
  }
  return ForEachById(*reg, instance_root, id, [&](TwoBoneIK& chain) {
    chain.use_pole = false;
  }) > 0u;
}

// ----------------------------------------------------------------------------

std::vector<std::string> AnimationSystem::twoBoneIKEndJoints(entt::entity instance_root) const {
  std::vector<std::string> names{};
  auto* reg = registryFor(instance_root);
  if (!reg) {
    return names;
  }
  ForEachAnimator(*reg, instance_root, [&](Animator&, Skin& skin) {
    if (!names.empty() || !skin.skeleton) {
      return;
    }
    auto const& skeleton = *skin.skeleton;
    for (uint32_t j = 0u; j < skeleton.names.size(); ++j) {
      if (ParentOf(skeleton, ParentOf(skeleton, j)) != kInvalidIndexU32) {
        names.push_back(skeleton.names[j]);
      }
    }
  });
  return names;
}

} // namespace "ecs"

/* -------------------------------------------------------------------------- */
