#include "aer/scene/ecs/animation_system.h"

#include <algorithm>
#include <optional>

#include "aer/scene/animation/ik.h"
#include "aer/scene/ecs/hierarchy.h"
#include "aer/scene/ecs/animation_components.h"
#include "aer/scene/ecs/animation/private/helpers.h"

/* -------------------------------------------------------------------------- */

namespace scene {

using namespace detail;

namespace {

template<typename Fn>
uint32_t ForEachIK(entt::registry& reg, entt::entity instance_root, IKId id, Fn&& fn) {
  uint32_t count = 0u;
  ForEachAnimator(reg, instance_root, [&](Animator& animator, Skin&) {
    for (auto& chain : animator.ik) {
      if (chain.id == id.index) {
        fn(chain);
        ++count;
      }
    }
  });
  return count;
}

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

// [TODO: make it non linear]
void TickTwoBoneIK(Animator& animator, float dt) {
  for (auto& chain : animator.ik) {
    if (chain.applied_weight == chain.weight) {
      continue;
    }
    if (chain.fade_rate <= 0.0f) {
      chain.applied_weight = chain.weight;
      continue;
    }
    float const delta = chain.weight - chain.applied_weight;
    float const step = chain.fade_rate * dt;
    chain.applied_weight = (std::abs(delta) <= step)
                         ? chain.weight
                         : chain.applied_weight + std::copysign(step, delta);
  }
}

void ApplyTwoBoneIK(Hierarchy& scene, Animator const& animator, Skin const& skin) {
  auto& reg = scene.registry;

  for (auto const& chain : animator.ik) {
    if (chain.applied_weight <= 0.0f) {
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
    quat const root_ik = lina::normalize(
      lina::qmul(lina::qinv(parent_rotation), ik.root, root.rotation)
    );
    quat const mid_ik = lina::normalize(
      lina::qmul(lina::qinv(root.rotation), ik.mid, mid.rotation)
    );

    float const w = std::min(chain.applied_weight, 1.0f);
    t_root->rotation = (w >= 1.0f) ? root_ik : lina::qlerp(t_root->rotation, root_ik, w);
    t_mid->rotation  = (w >= 1.0f) ? mid_ik  : lina::qlerp(t_mid->rotation,  mid_ik,  w);

    scene.updateSubtree(e_root);
  }
}

} // namespace "detail"

/* -------------------------------------------------------------------------- */

IKId AnimationSystem::addTwoBoneIK(entt::entity instance_root, TwoBoneIKDesc const& desc) {
  LOG_CHECK(scene_ != nullptr);
  auto& reg = scene_->registry;

  if (!IsInstanceRoot(reg, instance_root)) {
    LOGE("[Animation] addTwoBoneIK: entity is not an instance root.");
    return {};
  }

  IKId const id{next_ik_id_};
  uint32_t added_count = 0u;

  ForEachAnimator(reg, instance_root, [&](Animator& animator, Skin& skin) {
    if (!skin.skeleton) {
      return;
    }
    auto chain = ResolveTwoBoneIK(*skin.skeleton, desc);
    if (!chain || (std::max({chain->root, chain->mid, chain->end}) >= skin.joints.size())) {
      return;
    }

    chain->id = id.index;
    chain->weight = std::clamp(desc.weight, 0.0f, 1.0f);
    chain->applied_weight = chain->weight;

    // start on the current end position.
    WorldJoint end{};
    if (ReadWorld(reg, JointEntity(reg, skin, chain->end), end)) {
      chain->target = end.position;
    }

    // the pole starts on the mid joint, which keeps the animated bend plane.
    WorldJoint mid{};
    if (ReadWorld(reg, JointEntity(reg, skin, chain->mid), mid)) {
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
  LOG_CHECK(scene_ != nullptr);
  auto& reg = scene_->registry;

  if (!IsInstanceRoot(reg, instance_root)) {
    LOGE("[Animation] removeIK: entity is not an instance root.");
    return false;
  }

  uint32_t removed_count = 0u;
  ForEachAnimator(reg, instance_root, [&](Animator& animator, Skin&) {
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
  LOG_CHECK(scene_ != nullptr);
  auto& reg = scene_->registry;

  if (!IsInstanceRoot(reg, instance_root)) {
    LOGE("[Animation] setIKTarget: entity is not an instance root.");
    return false;
  }
  return ForEachIK(reg, instance_root, id, [&](TwoBoneIK& chain) {
    chain.target = world_position;
  }) > 0u;
}

// ----------------------------------------------------------------------------

bool AnimationSystem::setIKWeight(
  entt::entity instance_root,
  IKId id,
  float weight,
  float blend_seconds
) {
  LOG_CHECK(scene_ != nullptr);
  auto& reg = scene_->registry;

  if (!IsInstanceRoot(reg, instance_root)) {
    LOGE("[Animation] setIKWeight: entity is not an instance root.");
    return false;
  }

  float const target = std::clamp(weight, 0.0f, 1.0f);

  return ForEachIK(reg, instance_root, id, [&](TwoBoneIK& chain) {
    if (blend_seconds > 0.0f) {
      if (chain.weight == target) {
        return;
      }
      chain.weight = target;
      chain.fade_rate = std::abs(target - chain.applied_weight) / blend_seconds;
    } else {
      chain.weight = target;
      chain.applied_weight = target;
      chain.fade_rate = 0.0f;
    }
  }) > 0u;
}

// ----------------------------------------------------------------------------

bool AnimationSystem::setIKPole(entt::entity instance_root, IKId id, vec3 const& world_position) {
  LOG_CHECK(scene_ != nullptr);
  auto& reg = scene_->registry;

  if (!IsInstanceRoot(reg, instance_root)) {
    LOGE("[Animation] setIKPole: entity is not an instance root.");
    return false;
  }
  return ForEachIK(reg, instance_root, id, [&](TwoBoneIK& chain) {
    chain.pole = world_position;
    chain.use_pole = true;
  }) > 0u;
}

// ----------------------------------------------------------------------------

bool AnimationSystem::clearIKPole(entt::entity instance_root, IKId id) {
  LOG_CHECK(scene_ != nullptr);
  auto& reg = scene_->registry;

  if (!IsInstanceRoot(reg, instance_root)) {
    LOGE("[Animation] clearIKPole: entity is not an instance root.");
    return false;
  }
  return ForEachIK(reg, instance_root, id, [&](TwoBoneIK& chain) {
    chain.use_pole = false;
  }) > 0u;
}

// ----------------------------------------------------------------------------

float AnimationSystem::ikWeight(entt::entity instance_root, IKId id) const {
  LOG_CHECK(scene_ != nullptr);
  auto& reg = scene_->registry;

  float weight = 0.0f;
  if (!IsInstanceRoot(reg, instance_root)) {
    return weight;
  }
  bool found = false;
  ForEachIK(reg, instance_root, id, [&](TwoBoneIK& chain) {
    if (!found) {
      found = true;
      weight = chain.applied_weight;
    }
  });
  return weight;
}

// ----------------------------------------------------------------------------

vec3 AnimationSystem::ikPole(entt::entity instance_root, IKId id) const {
  LOG_CHECK(scene_ != nullptr);
  auto& reg = scene_->registry;

  vec3 pole{};
  if (!IsInstanceRoot(reg, instance_root)) {
    return pole;
  }
  bool found = false;
  ForEachIK(reg, instance_root, id, [&](TwoBoneIK& chain) {
    if (!found) {
      found = true;
      pole = chain.pole;
    }
  });
  return pole;
}

// ----------------------------------------------------------------------------

vec3 AnimationSystem::ikTarget(entt::entity instance_root, IKId id) const {
  LOG_CHECK(scene_ != nullptr);
  auto& reg = scene_->registry;

  vec3 target{};
  if (!IsInstanceRoot(reg, instance_root)) {
    return target;
  }
  bool found = false;
  ForEachIK(reg, instance_root, id, [&](TwoBoneIK& chain) {
    if (!found) {
      found = true;
      target = chain.target;
    }
  });
  return target;
}

// ----------------------------------------------------------------------------

std::vector<std::string> AnimationSystem::twoBoneIKEndJoints(entt::entity instance_root) const {
  LOG_CHECK(scene_ != nullptr);
  auto& reg = scene_->registry;

  std::vector<std::string> names{};
  if (!IsInstanceRoot(reg, instance_root)) {
    return names;
  }
  ForEachAnimator(reg, instance_root, [&](Animator&, Skin& skin) {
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

} // namespace "scene"

/* -------------------------------------------------------------------------- */