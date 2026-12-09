#include "aer/world/animation/system/modifiers/chain_ik.h"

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
std::unique_ptr<ChainIK> ResolveChainIK(assets::Skeleton const& skeleton, ChainIK::Desc const& desc) {
  uint32_t const end = skeleton.findJoint(std::string{desc.end});
  if (end == kInvalidIndexU32) {
    return nullptr;
  }

  uint32_t const bones = std::max(desc.length, 2u);
  std::vector<uint32_t> joints{end};
  for (uint32_t i = 0u; i < bones; ++i) {
    auto const parent = ParentOf(skeleton, joints.back());
    if (parent == kInvalidIndexU32) {
      LOGW("[Animation] chain IK: \"{}\" has fewer than {} bone(s) above it.", desc.end, bones);
      return nullptr;
    }
    joints.push_back(parent);
  }
  std::ranges::reverse(joints);

  auto chain = std::make_unique<ChainIK>();
  chain->joints = std::move(joints);
  chain->blend.set(std::clamp(desc.weight, 0.0f, 1.0f), 0.0f);  // no fade
  chain->params.max_iterations = std::clamp(desc.params.max_iterations, 1u, 64u);
  chain->params.tolerance = std::max(desc.params.tolerance, 1.0e-5f);
  chain->setLimits(desc.limits);
  return chain;
}

} // namespace

/* -------------------------------------------------------------------------- */

std::unique_ptr<ChainIK> ChainIK::Create(
  entt::registry const& reg,
  component::Skin const& skin,
  Desc const& desc
) {
  if (!skin.skeleton) {
    return nullptr;
  }
  auto chain = ResolveChainIK(*skin.skeleton, desc);
  if (!chain || std::ranges::any_of(chain->joints, [&](uint32_t j) {
        return j >= skin.joints.size();
      })) {
    return nullptr;
  }

  // start on the current end position.
  WorldJoint end{};
  if (ReadWorld(reg, JointEntity(reg, skin, chain->joints.back()), end)) {
    chain->target = end.position;
  }

  // the pole starts on a middle joint, which keeps the animated bend.
  WorldJoint mid{};
  if (ReadWorld(reg, JointEntity(reg, skin, chain->joints[chain->joints.size() / 2u]), mid)) {
    chain->pole = mid.position;
  }
  return chain;
}

// ----------------------------------------------------------------------------

void ChainIK::setLimits(std::span<LimitDesc const> descs) {
  limits.clear();
  if (descs.empty()) {
    return;
  }
  size_t const bones = joints.size() - 1u;
  limits.resize(bones);
  for (size_t i = 0u; i < std::min(bones, descs.size()); ++i) {
    limits[i].max_angle = lina::radians(std::clamp(descs[i].max_angle, 0.0f, 180.0f));
    limits[i].hinge = descs[i].hinge;
  }
}

// ----------------------------------------------------------------------------

/* Solve the chain with FABRIK. Joints are rotated root to tip: each one gets its own
 * solved world rotation (delta * original world rotation) expressed in the space of
 * its current parent. */
void ChainIK::solve(ModifierContext const& ctx) {
  size_t const n = joints.size();
  if ((blend.applied <= 0.0f) || (n < 2u)) {
    return;
  }
  auto& reg = ctx.scene.registry;

  entities_.clear();
  from_.clear();
  rotations_.clear();

  for (auto const joint : joints) {
    auto const e = JointEntity(reg, ctx.skin, joint);
    WorldJoint world{};
    if (!ReadWorld(reg, e, world) || !reg.all_of<component::Transform>(e)) {
      return;
    }
    entities_.push_back(e);
    from_.push_back(world.position);
    rotations_.push_back(world.rotation);
  }

  to_ = from_;
  std::optional<vec3> const pole_opt = use_pole ? std::optional<vec3>{pole}
                                                : std::nullopt;
  (void)animation::SolveFABRIK(to_, target, params, pole_opt, limits);

  deltas_.assign(n, quat{lina::identity});
  animation::ComputeChainDeltas(from_, to_, deltas_);

  float const w = std::min(blend.applied, 1.0f);

  // The end joint has no bone: it keeps its local rotation.
  for (size_t i = 0u; i + 1u < n; ++i) {
    auto& transform = reg.get<component::Transform>(entities_[i]);

    quat const solved = WorldDeltaToLocal(
      ParentWorldRotation(reg, entities_[i]), deltas_[i], rotations_[i]
    );
    transform.rotation = (w >= 1.0f)
                       ? solved
                       : lina::qlerp(transform.rotation, solved, w);
    ctx.scene.updateSubtree(entities_[i]);
  }
}

} // namespace "ecs"

/* -------------------------------------------------------------------------- */