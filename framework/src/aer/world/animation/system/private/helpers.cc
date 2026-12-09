#include "aer/world/animation/system/private/helpers.h"

#include <cmath>
#include <algorithm>

/* -------------------------------------------------------------------------- */

namespace ecs::detail {

using namespace animation;

bool IsInstanceRoot(entt::registry const& reg, entt::entity e) {
  return reg.valid(e) && reg.all_of<component::Instance>(e);
}

// ----------------------------------------------------------------------------

entt::entity FindInstanceRoot(entt::registry const& reg, entt::entity e) {
  while (e != entt::null) {
    if (reg.all_of<component::Instance>(e)) {
      return e;
    }
    e = reg.get<component::Node>(e).parent;
  }
  return entt::entity{entt::null};
}

// ----------------------------------------------------------------------------

entt::entity JointEntity(entt::registry const& reg, Skin const& skin, uint32_t joint) {
  if (joint >= skin.joints.size()) {
    return entt::entity{entt::null};
  }
  auto const e = skin.joints[joint];
  return reg.valid(e) ? e : entt::entity{entt::null};
}

// ----------------------------------------------------------------------------

bool ReadWorld(entt::registry const& reg, entt::entity e, WorldJoint& out) {
  if (e == entt::null) {
    return false;
  }
  auto const* global = reg.try_get<component::GlobalTransform>(e);
  if (!global) {
    return false;
  }
  vec3 scale{};
  lina::decompose_transform_from_matrix(
    global->worldMatrix,
    out.position,
    out.rotation,
    scale
  );
  return true;
}

// ----------------------------------------------------------------------------

quat ParentWorldRotation(entt::registry const& reg, entt::entity e) {
  WorldJoint parent{};
  auto const p = reg.get<component::Node>(e).parent;
  if ((p != entt::null) && ReadWorld(reg, p, parent)) {
    return parent.rotation;
  }
  return quat{lina::identity};
}

// ----------------------------------------------------------------------------

quat WorldDeltaToLocal(quat const& parent_world, quat const& delta, quat const& world) {
  return lina::normalize(lina::qmul(lina::qinv(parent_world), delta, world));
}

// ----------------------------------------------------------------------------

uint32_t ParentOf(assets::Skeleton const& skeleton, uint32_t joint) {
  return (joint < skeleton.parents.size()) ? skeleton.parents[joint]
                                           : kInvalidIndexU32;
}

// ----------------------------------------------------------------------------

void AddModifier(Animator& animator, std::unique_ptr<Modifier> modifier) {
  auto const order = SolveOrder(modifier->kind());
  auto const where = std::ranges::upper_bound(
    animator.modifiers, order, {},
    [](auto const& m) { return SolveOrder(m->kind()); }
  );
  animator.modifiers.insert(where, std::move(modifier));
}

// ----------------------------------------------------------------------------

void StartMotion(
  Animator& animator,
  PoseCache& cache,
  std::unique_ptr<PoseNode> motion,
  float fade_duration
) {
  if ((fade_duration > 0.0f) && !animator.pose.joints.empty()) {
    auto snapshot = cache.acquire(animator.pose.joints.size());
    *snapshot = animator.pose;
    motion = std::make_unique<FadeNode>(
      std::move(motion), std::move(snapshot), fade_duration
    );
  }
  animator.root = std::move(motion);
  animator.playing = true;
  animator.finished = false;
  animator.resample = false;
}

// ----------------------------------------------------------------------------

void StartClip(
  Animator& animator,
  PoseCache& cache,
  assets::Skeleton const& skeleton,
  uint32_t clip,
  bool loop,
  float fade_duration
) {
  LOG_CHECK(clip < skeleton.clips.size());
  StartMotion(
    animator,
    cache,
    std::make_unique<ClipNode>(skeleton.clips[clip], loop, animator.speed < 0.0f),
    fade_duration
  );
}

} // namespace "ecs::detail"

/* -------------------------------------------------------------------------- */