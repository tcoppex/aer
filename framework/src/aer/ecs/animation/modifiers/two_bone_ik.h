#ifndef AER_ECS_ANIMATION_MODIFIERS_TWO_BONE_IK_H_
#define AER_ECS_ANIMATION_MODIFIERS_TWO_BONE_IK_H_

#include <memory>
#include <string_view>

#include "entt/entt.hpp"

#include "aer/ecs/animation/modifiers/modifier.h"

/* -------------------------------------------------------------------------- */

namespace ecs {

/* Bends a root -> mid -> end chain so its end reaches a world space target. */
struct TwoBoneIK final : Modifier {
  static constexpr ModifierKind kKind = ModifierKind::TwoBoneIK;

  struct Desc {
    std::string_view root{};   // empty = parent of `mid`
    std::string_view mid{};    // empty = parent of `end`
    std::string_view end{};
    float weight{1.0f};
  };

  /* Null if the joints do not form a direct two-bone chain of this skin.
   * The target and the pole start on the current end and mid positions. */
  [[nodiscard]]
  static std::unique_ptr<TwoBoneIK> Create(
    entt::registry const& reg,
    component::Skin const& skin,
    Desc const& desc
  );

  TwoBoneIK() : Modifier(kKind) {}

  void solve(ModifierContext const& ctx) override {
    apply(ctx, blend.applied);
  }

  void apply(ModifierContext const& ctx, float weight);

  void setPole(vec3 const& world_position) {
    pole = world_position;
    use_pole = true;
  }

  void clearPole() { use_pole = false; }

 public:
  uint32_t root{kInvalidIndexU32};   // joint indices
  uint32_t mid{kInvalidIndexU32};
  uint32_t end{kInvalidIndexU32};
  vec3 target{};                     // world space
  vec3 pole{};
  bool use_pole{false};
};

} // namespace "ecs"

/* -------------------------------------------------------------------------- */

#endif // AER_ECS_ANIMATION_MODIFIERS_TWO_BONE_IK_H_