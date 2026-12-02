#ifndef AER_ECS_ANIMATION_MODIFIERS_CHAIN_IK_H_
#define AER_ECS_ANIMATION_MODIFIERS_CHAIN_IK_H_

#include <memory>
#include <span>
#include <string_view>
#include <vector>

#include "entt/entt.hpp"

#include "aer/animation/ik.h"   // FABRIKParams, FABRIKLimit
#include "aer/ecs/animation/modifiers/modifier.h"

/* -------------------------------------------------------------------------- */

namespace ecs {

/* Bends an N-joint chain (FABRIK) so its end reaches a world space target. */
struct ChainIK final : Modifier {
  static constexpr ModifierKind kKind = ModifierKind::ChainIK;

  struct LimitDesc {
    float max_angle{180.0f};  // degrees from the reference direction (180 = free)
    bool hinge{false};        // bend only about the animated bend axis, never backward
  };

  struct Desc {
    std::string_view end{};
    uint32_t length{3};       // bones from `end` toward the root (>= 2)
    float weight{1.0f};
    animation::FABRIKParams params{};
    std::vector<LimitDesc> limits{};   // per bone from the root, missing = free
  };

  /* Null if the chain does not exist in this skin. The target and the pole start
   * on the current end and on a middle joint. */
  [[nodiscard]]
  static std::unique_ptr<ChainIK> Create(
    entt::registry const& reg,
    component::Skin const& skin,
    Desc const& desc
  );

  ChainIK() : Modifier(kKind) {}

  void solve(ModifierContext const& ctx) override;

  /* One limit per bone from the root, missing = free, empty = all free. */
  void setLimits(std::span<LimitDesc const> descs);

  void setPole(vec3 const& world_position) {
    pole = world_position;
    use_pole = true;
  }

  void clearPole() { use_pole = false; }

 public:
  std::vector<uint32_t> joints{};     // root-most first, the last one is the end
  vec3 target{};                      // world space
  vec3 pole{};
  bool use_pole{false};
  animation::FABRIKParams params{};
  std::vector<animation::FABRIKLimit> limits{};   // per bone from the root, empty = free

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

#endif // AER_ECS_ANIMATION_MODIFIERS_CHAIN_IK_H_