#include "aer/world/animation/system/modifiers/look_at.h"

#include <algorithm>
#include <cmath>

#include "aer/world/animation/ik.h"
#include "aer/world/ecs/hierarchy.h"
#include "aer/world/animation/system/animation_components.h"
#include "aer/world/animation/system/private/helpers.h"

/* -------------------------------------------------------------------------- */

namespace ecs {

using namespace detail;

namespace {

/* Rotate a joint about its own origin by a world space delta, and refresh its subtree. */
bool RotateJointWorld(Hierarchy& scene, entt::entity e, quat const& delta) {
  auto& reg = scene.registry;

  WorldJoint joint{};
  if (!ReadWorld(reg, e, joint)) {
    return false;
  }
  auto* transform = reg.try_get<component::Transform>(e);
  if (!transform) {
    return false;
  }
  transform->rotation = WorldDeltaToLocal(
    ParentWorldRotation(reg, e), delta, joint.rotation
  );
  scene.updateSubtree(e);
  return true;
}

[[nodiscard]]
std::unique_ptr<LookAt> ResolveLookAt(assets::Skeleton const& skeleton, LookAt::Desc const& desc) {
  uint32_t const head = skeleton.findJoint(std::string{desc.head});
  if (head == kInvalidIndexU32) {
    return nullptr;
  }

  uint32_t const length = std::max(desc.length, 1u);
  std::vector<uint32_t> joints{head};
  for (uint32_t i = 1u; i < length; ++i) {
    auto const parent = ParentOf(skeleton, joints.back());
    if (parent == kInvalidIndexU32) {
      LOGW("[Animation] look-at: \"{}\" has fewer than {} joint(s) in its chain.", desc.head, length);
      return nullptr;
    }
    joints.push_back(parent);
  }
  std::ranges::reverse(joints);   // root-most first

  auto look = std::make_unique<LookAt>();

  // Linear ramp toward the head (1, 2, 3 ... normalized).
  float const total = 0.5f * static_cast<float>(length) * static_cast<float>(length + 1u);
  for (uint32_t i = 0u; i < length; ++i) {
    look->links.push_back({
      .joint = joints[i],
      .weight = static_cast<float>(i + 1u) / total
    });
  }

  auto const &dp = desc.params;
  auto & lp = look->params;

  float const aim_length = lina::length(dp.aim);
  lp.aim        = (aim_length > lina::kEpsilon) ? (dp.aim / aim_length)
                                                : vec3(0.0f, 0.0f, 1.0f);
  lp.weight     = std::clamp(dp.weight, 0.0f, 1.0f);
  lp.max_angle  = std::clamp(dp.max_angle, 0.0f, 120.0f);
  lp.fade_angle = std::max(dp.fade_angle, 1.0f);
  lp.smooth     = std::max(dp.smooth, 0.0f);

  look->blend.set(lp.weight, 0.0f);  // no fade

  return look;
}

} // namespace

/* -------------------------------------------------------------------------- */

std::unique_ptr<LookAt> LookAt::Create(
  entt::registry const& reg,
  component::Skin const& skin,
  Desc const& desc
) {
  if (!skin.skeleton) {
    return nullptr;
  }
  auto look = ResolveLookAt(*skin.skeleton, desc);
  if (!look) {
    return nullptr;
  }
  for (auto const& link : look->links) {
    if (link.joint >= skin.joints.size()) {
      return nullptr;
    }
  }

  // start straight ahead of the head.
  WorldJoint head{};
  if (ReadWorld(reg, JointEntity(reg, skin, look->links.back().joint), head)) {
    look->target = head.position
                 + lina::normalize(lina::qrot(head.rotation, look->params.aim));
  }
  return look;
}

// ----------------------------------------------------------------------------

/* Aim the head at the target. Solved before the IK chains so their targets stay put. */
void LookAt::solve(ModifierContext const& ctx) {
  auto& reg = ctx.scene.registry;
  quat const identity{lina::identity};

  if ((blend.applied <= 0.0f) || links.empty()) {
    // restart from the animation when it comes back
    has_direction = false;
    return;
  }

  WorldJoint head{};
  if (!ReadWorld(reg, JointEntity(reg, ctx.skin, links.back().joint), head)) {
    return;
  }

  vec3 const to_target = target - head.position;
  float const distance = lina::length(to_target);
  if (distance < lina::kEpsilon) {
    return;
  }

  // Where the head looks in the animation, and where it should look.
  vec3 const aim = lina::normalize(lina::qrot(head.rotation, params.aim));
  vec3 const new_aim = animation::LimitLookDirection(
    aim, to_target / distance,
    lina::radians(params.max_angle), lina::radians(params.fade_angle)
  );

  // Smooth the world direction (the head keeps tracking while the body animates).
  float const k = (params.smooth > 0.0f)
    ? (1.0f - std::exp(-params.smooth * ctx.dt)) : 1.0f;
  if (!has_direction) {
    direction = aim;
    has_direction = true;
  }
  vec3 const blended = direction + (new_aim - direction) * k;
  direction = (lina::length(blended) > 1.0e-4f) ? lina::normalize(blended) : new_aim;

  quat const total = lina::qlerp(
    identity,
    lina::shortest_arc(aim, direction),
    std::min(blend.applied, 1.0f)
  );

  // Root to tip. The parts share an axis, so their angles add up to the full swing.
  for (auto const& link : links) {
    RotateJointWorld(
      ctx.scene,
      JointEntity(reg, ctx.skin, link.joint),
      lina::qlerp(identity, total, link.weight)
    );
  }
}

// ----------------------------------------------------------------------------

std::optional<LookAt::Aim> LookAt::currentAim(
  entt::registry const& reg,
  component::Skin const& skin
) const {
  if (links.empty()) {
    return std::nullopt;
  }
  WorldJoint head{};
  if (!ReadWorld(reg, JointEntity(reg, skin, links.back().joint), head)) {
    return std::nullopt;
  }
  return Aim{
    .origin    = head.position,
    .direction = lina::normalize(lina::qrot(head.rotation, params.aim)),
  };
}

} // namespace "ecs"

/* -------------------------------------------------------------------------- */