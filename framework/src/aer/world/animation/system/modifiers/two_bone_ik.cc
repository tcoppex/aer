#include "aer/world/animation/system/modifiers/two_bone_ik.h"

#include <algorithm>
#include <optional>

#include "aer/world/animation/ik.h"
#include "aer/world/ecs/hierarchy.h"
#include "aer/world/animation/system/animation_components.h"
#include "aer/world/animation/system/private/helpers.h"

/* -------------------------------------------------------------------------- */

namespace ecs {

using namespace detail;

namespace {

[[nodiscard]]
std::unique_ptr<TwoBoneIK> ResolveTwoBoneIK(
  assets::Skeleton const& skeleton,
  TwoBoneIK::Desc const& desc
) {
  auto parent_of = [&](uint32_t j) { return ParentOf(skeleton, j); };

  uint32_t const end = skeleton.findJoint(std::string{desc.end});
  if (end == kInvalidIndexU32) {
    return nullptr;
  }
  uint32_t const mid = desc.mid.empty() ? parent_of(end)
                                        : skeleton.findJoint(std::string{desc.mid});
  if (mid == kInvalidIndexU32) {
    return nullptr;
  }
  uint32_t const root = desc.root.empty() ? parent_of(mid)
                                          : skeleton.findJoint(std::string{desc.root});
  if (root == kInvalidIndexU32) {
    return nullptr;
  }

  if ((parent_of(end) != mid) || (parent_of(mid) != root)) {
    LOGW("[Animation] IK: \"{}\" is not a direct two-bone chain.", desc.end);
    return nullptr;
  }

  auto ik = std::make_unique<TwoBoneIK>();
  ik->root = root;
  ik->mid  = mid;
  ik->end  = end;
  return ik;
}

} // namespace

/* -------------------------------------------------------------------------- */

std::unique_ptr<TwoBoneIK> TwoBoneIK::Create(
  entt::registry const& reg,
  component::Skin const& skin,
  Desc const& desc
) {
  if (!skin.skeleton) {
    return nullptr;
  }
  auto ik = ResolveTwoBoneIK(*skin.skeleton, desc);
  if (!ik || (std::max({ik->root, ik->mid, ik->end}) >= skin.joints.size())) {
    return nullptr;
  }

  ik->blend.set(std::clamp(desc.weight, 0.0f, 1.0f), 0.0f); // no fade

  // start on the current end position.
  WorldJoint end_world{};
  if (ReadWorld(reg, JointEntity(reg, skin, ik->end), end_world)) {
    ik->target = end_world.position;
  }

  // the pole starts on the mid joint, which keeps the animated bend plane.
  WorldJoint mid_world{};
  if (ReadWorld(reg, JointEntity(reg, skin, ik->mid), mid_world)) {
    ik->pole = mid_world.position;
  }
  return ik;
}

// ----------------------------------------------------------------------------

void TwoBoneIK::apply(ModifierContext const& ctx, float weight) {
  if (weight <= 0.0f) {
    return;
  }
  auto& reg = ctx.scene.registry;

  auto const e_root = JointEntity(reg, ctx.skin, root);
  auto const e_mid  = JointEntity(reg, ctx.skin, mid);
  auto const e_end  = JointEntity(reg, ctx.skin, end);

  WorldJoint w_root{}, w_mid{}, w_end{};
  if (!ReadWorld(reg, e_root, w_root)
   || !ReadWorld(reg, e_mid, w_mid)
   || !ReadWorld(reg, e_end, w_end)) {
    return;
  }

  auto* t_root = reg.try_get<component::Transform>(e_root);
  auto* t_mid  = reg.try_get<component::Transform>(e_mid);
  if (!t_root || !t_mid) {
    return;
  }

  std::optional<vec3> const pole_opt = use_pole ? std::optional<vec3>{pole}
                                                : std::nullopt;
  auto const ik = animation::SolveTwoBoneIK(
    w_root.position, w_mid.position, w_end.position, target, pole_opt
  );

  // World deltas back to local rotations.
  quat const root_ik = WorldDeltaToLocal(ParentWorldRotation(reg, e_root), ik.root, w_root.rotation);
  quat const mid_ik  = WorldDeltaToLocal(w_root.rotation, ik.mid, w_mid.rotation);

  float const w = std::min(weight, 1.0f);
  t_root->rotation = (w >= 1.0f) ? root_ik : lina::qlerp(t_root->rotation, root_ik, w);
  t_mid->rotation  = (w >= 1.0f) ? mid_ik  : lina::qlerp(t_mid->rotation,  mid_ik,  w);

  ctx.scene.updateSubtree(e_root);
}

} // namespace "ecs"

/* -------------------------------------------------------------------------- */