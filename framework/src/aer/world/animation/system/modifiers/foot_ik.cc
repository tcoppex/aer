#include "aer/world/animation/system/modifiers/foot_ik.h"

#include <cmath>
#include <algorithm>
#include <limits>

#include "aer/world/animation/ik_states.h"           // for CollisionQuery
#include "aer/world/ecs/hierarchy.h"
#include "aer/world/animation/system/animation_components.h"
#include "aer/world/animation/system/private/helpers.h"

/* -------------------------------------------------------------------------- */

namespace ecs {

using namespace detail;

namespace {

[[nodiscard]]
bool IsAncestor(assets::Skeleton const& skeleton, uint32_t ancestor, uint32_t joint) {
  for (size_t i = 0u; i < skeleton.parents.size(); ++i) {
    joint = ParentOf(skeleton, joint);
    if (joint == kInvalidIndexU32) {
      return false;
    }
    if (joint == ancestor) {
      return true;
    }
  }
  return false;
}

[[nodiscard]]
uint32_t CommonAncestor(
  assets::Skeleton const& skeleton,
  std::vector<uint32_t> const& joints
) {
  if (joints.empty()) {
    return kInvalidIndexU32;
  }
  uint32_t candidate = ParentOf(skeleton, joints.front());
  for (size_t i = 0u; (i < skeleton.parents.size()) && (candidate != kInvalidIndexU32); ++i) {
    bool const shared = std::ranges::all_of(joints, [&](uint32_t j) {
      return IsAncestor(skeleton, candidate, j);
    });
    if (shared) {
      return candidate;
    }
    candidate = ParentOf(skeleton, candidate);
  }
  return kInvalidIndexU32;
}

} // namespace

/* -------------------------------------------------------------------------- */

std::unique_ptr<FootIK> FootIK::Create(
  entt::registry const& reg,
  component::Skin const& skin,
  Desc const& desc
) {
  if (!skin.skeleton || desc.feet.empty()) {
    return nullptr;
  }
  auto const& skeleton = *skin.skeleton;

  auto foot = std::make_unique<FootIK>();
  for (auto const name : desc.feet) {
    auto ik = TwoBoneIK::Create(reg, skin, TwoBoneIK::Desc{ .end = name });
    if (!ik) {
      return nullptr;
    }
    foot->legs.push_back(Leg{ .ik = std::move(ik) });
  }

  std::vector<uint32_t> roots{};
  roots.reserve(foot->legs.size());
  for (auto const& leg : foot->legs) {
    roots.push_back(leg.ik->root);
  }
  foot->pelvis = desc.pelvis.empty() ? CommonAncestor(skeleton, roots)
                                     : skeleton.findJoint(std::string{desc.pelvis});

  if ((foot->pelvis == kInvalidIndexU32) || (foot->pelvis >= skin.joints.size())) {
    LOGW("[Animation] foot IK: invalid pelvis joint (\"{}\"), the legs share no common ancestor.",
         desc.pelvis);
    return nullptr;
  }
  for (auto const& leg : foot->legs) {
    if (!IsAncestor(skeleton, foot->pelvis, leg.ik->root)) {
      LOGW("[Animation] foot IK: pelvis \"{}\" is not an ancestor of leg root \"{}\".",
           skeleton.names[foot->pelvis], skeleton.names[leg.ik->root]);
      return nullptr;
    }
  }

  foot->setParams(desc.params);
  foot->blend.set(std::clamp(desc.weight, 0.0f, 1.0f), 0.0f);  // no fade

  return foot;
}

// ----------------------------------------------------------------------------

void FootIK::setParams(Params const& desc) {
  params = desc;
  params.probe_height = std::max(desc.probe_height, 0.0f);
  params.probe_depth  = std::max(desc.probe_depth, 0.0f);
  params.blend_height = std::max(desc.blend_height, 1.0e-3f);
  params.smooth       = std::max(desc.smooth, 0.0f);
  params.max_angle    = std::clamp(desc.max_angle, 0.0f, 90.0f);
}

// ----------------------------------------------------------------------------

/* Probe the ground, aim each leg at it and lower the pelvis if needed. */
void FootIK::prepare(ModifierContext const& ctx) {
  active_ = false;
  auto& reg = ctx.scene.registry;

  WorldJoint instance{};
  if ( !ctx.ground
    || !ReadWorld(reg, FindInstanceRoot(reg, ctx.entity), instance)) {
    return;
  }

  if (params.ankle_height < 0.0f) {
    WorldJoint end{};
    if (ReadWorld(reg, JointEntity(reg, ctx.skin, legs.front().ik->end), end)) {
      params.ankle_height = std::max(end.position.y - instance.position.y, 0.0f);
    }
    if (params.ankle_height < 0.0f) {
      return;
    }
  }

  float const k = (params.smooth > 0.0f)
                ? (1.0f - std::exp(-params.smooth * ctx.dt))
                : 1.0f;
  float const animated_floor = instance.position.y + params.ankle_height;

  float drop = 0.0f;

  for (auto& leg : legs) {
    auto& ik = *leg.ik;

    WorldJoint end{};
    if (!ReadWorld(reg, JointEntity(reg, ctx.skin, ik.end), end)) {
      continue;
    }
    vec3 const p = end.position;
    vec3 const pp = vec3(p.x, p.y + params.probe_height, p.z);

    // Calculate how far is the floor from what the animation expects.
    float floor_y = -std::numeric_limits<float>::infinity();
    float delta = 0.0f;
    vec3 normal{0.0f, 1.0f, 0.0f};
    animation::CollisionHit hit{};
    if (ctx.ground(pp, params.probe_height + params.probe_depth, hit)) {
      floor_y = hit.position.y + params.ankle_height;
      delta = floor_y - animated_floor;
      normal = hit.normal;
    }
    leg.offset += (delta - leg.offset) * k;
    leg.normal = lina::normalize(leg.normal + (normal - leg.normal) * k);

    // A foot follows the ground while it is planted, and is free once lifted.
    float const lift = (p.y - animated_floor) / params.blend_height;
    float const planted = 1.0f - std::clamp(lift, 0.0f, 1.0f);
    leg.planted = planted;

    float const y = std::max(p.y + leg.offset * planted, floor_y);
    ik.target = vec3(p.x, y, p.z);

    // Only feet pushed below the animation pull the pelvis down.
    drop = std::min(drop, (y - p.y) * std::min(blend.applied, 1.0f));
  }
  active_ = true;

  pelvis_offset += (drop - pelvis_offset) * k;
  if (std::abs(pelvis_offset) < 1.0e-5f) {
    return;
  }

  auto const e_pelvis = JointEntity(reg, ctx.skin, pelvis);
  auto* transform = (e_pelvis != entt::null) ? reg.try_get<component::Transform>(e_pelvis) : nullptr;
  if (!transform) {
    return;
  }

  // World space offset to the local space of the pelvis' parent.
  vec3 offset{0.0f, pelvis_offset, 0.0f};
  if (auto const parent = reg.get<component::Node>(e_pelvis).parent; parent != entt::null) {
    if (auto const* global = reg.try_get<component::GlobalTransform>(parent)) {
      offset = lina::mul(lina::inverse(lina::to_mat3(global->worldMatrix)), offset);
    }
  }
  transform->translation += offset;
  ctx.scene.updateSubtree(e_pelvis);
}

// ----------------------------------------------------------------------------

void FootIK::solve(ModifierContext const& ctx) {
  if (!active_) {
    return;
  }
  for (auto& leg : legs) {
    leg.ik->apply(ctx, blend.applied);
  }
}

// ----------------------------------------------------------------------------

/* Rotate each foot about its ankle so its sole follows the ground normal.
 * Runs once every leg is solved, the foot's world rotation depends on it. */
void FootIK::finalize(ModifierContext const& ctx) {
  if (!active_ || !params.align) {
    return;
  }
  auto& reg = ctx.scene.registry;

  float const max_angle = lina::radians(params.max_angle);
  for (auto const& leg : legs) {
    float const s = leg.planted * std::min(blend.applied, 1.0f);
    if (s <= 1.0e-4f) {
      continue;
    }

    auto const e_end = JointEntity(reg, ctx.skin, leg.ik->end);
    WorldJoint end{};
    if (!ReadWorld(reg, e_end, end)) {
      continue;
    }
    auto* transform = reg.try_get<component::Transform>(e_end);
    if (!transform) {
      continue;
    }

    // World space tilt from the up axis to the ground normal, limited and weighted.
    quat delta = lina::shortest_arc(vec3(0.0f, 1.0f, 0.0f), leg.normal);
    if (lina::qangle(delta) > max_angle) {
      delta = lina::rotation_quat(lina::qaxis(delta), max_angle);
    }
    delta = lina::qlerp(quat(0.0f, 0.0f, 0.0f, 1.0f), delta, s);

    transform->rotation = WorldDeltaToLocal(
      ParentWorldRotation(reg, e_end), delta, end.rotation
    );
    ctx.scene.updateSubtree(e_end);
  }
}

} // namespace "ecs"

/* -------------------------------------------------------------------------- */
