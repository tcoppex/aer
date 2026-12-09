#ifndef AER_WORLD_ANIMATION_SYSTEM_MODIFIERS_CHAIN_IK_H_
#define AER_WORLD_ANIMATION_SYSTEM_MODIFIERS_CHAIN_IK_H_

#include <memory>
#include <span>
#include <string_view>
#include <vector>

#include "entt/entt.hpp"

#include "aer/world/animation/ik.h"             // FABRIKParams, FABRIKLimit
#include "aer/world/animation/system/modifier.h"

/* -------------------------------------------------------------------------- */

namespace ecs {

//
//    ChainIK
//
//  Inverse Kinematic on an N-joint chain (FABRIK) supporting constraints.
//
struct ChainIK final : Modifier {
  static constexpr ModifierKind kKind = ModifierKind::ChainIK;

  struct LimitDesc {
    float max_angle{180.0f};            // dof from the direction (180 = free)
    bool hinge{false};                  // bend only about the bend axis, never backward
  };

  struct Desc {
    std::string_view end{};
    uint32_t length{3};                 // bones from `end` toward the root (>= 2)
    float weight{1.0f};
    animation::FABRIKParams params{};
    std::vector<LimitDesc> limits{};    // missing = free
  };

  [[nodiscard]]
  static
  std::unique_ptr<ChainIK> Create(
    entt::registry const& reg,
    component::Skin const& skin,
    Desc const& desc
  );

  ChainIK() : Modifier(kKind) {}

  void solve(ModifierContext const& ctx) override;

  /* One limit per bone from the root (missing = free, empty = all free). */
  void setLimits(std::span<LimitDesc const> descs);

  void setPole(vec3 const& world_position) {
    pole = world_position;
    use_pole = true;
  }

  void clearPole() {
    use_pole = false;
  }

 public:
  std::vector<uint32_t> joints{};     // root-most first, the last one is the end
  vec3 target{};
  vec3 pole{};
  bool use_pole{false};
  animation::FABRIKParams params{};
  std::vector<animation::FABRIKLimit> limits{};

 private:
  // Scratch buffers, reused every solve.
  std::vector<entt::entity> entities_{};
  std::vector<vec3> from_{};
  std::vector<vec3> to_{};
  std::vector<quat> rotations_{};
  std::vector<quat> deltas_{};
};

} // namespace "ecs"

/* -------------------------------------------------------------------------- */

#endif // AER_WORLD_ANIMATION_SYSTEM_MODIFIERS_CHAIN_IK_H_