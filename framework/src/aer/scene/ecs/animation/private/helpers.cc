#include "aer/scene/ecs/animation/private/helpers.h"

#include <cmath>

/* -------------------------------------------------------------------------- */

namespace scene::detail {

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

uint32_t ParentOf(Skeleton const& skeleton, uint32_t joint) {
  return (joint < skeleton.parents.size()) ? skeleton.parents[joint]
                                           : kInvalidIndexU32;
}

// ----------------------------------------------------------------------------

void StepWeight(float& applied, float target, float rate, float dt) {
  if (applied == target) {
    return;
  }
  if (rate <= 0.0f) {
    applied = target;
    return;
  }
  float const delta = target - applied;
  float const step = rate * dt;
  applied = (std::abs(delta) <= step) ? target : applied + std::copysign(step, delta);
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
  Skeleton const& skeleton,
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

} // namespace "scene::detail"
