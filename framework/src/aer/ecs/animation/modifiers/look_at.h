#ifndef AER_ECS_ANIMATION_MODIFIERS_LOOK_AT_H_
#define AER_ECS_ANIMATION_MODIFIERS_LOOK_AT_H_

#include <memory>
#include <optional>
#include <string_view>
#include <vector>

#include "entt/entt.hpp"

#include "aer/ecs/animation/modifiers/modifier.h"

/* -------------------------------------------------------------------------- */

namespace ecs {

/* Turns a chain of joints (spine, neck, head) so the head aims at a world space target. */
struct LookAt final : Modifier {
  static constexpr ModifierKind kKind = ModifierKind::LookAt;

  struct Link {
    uint32_t joint{kInvalidIndexU32};
    float weight{0.0f};
  };

  struct Params {
    vec3 aim{0.0f, 0.0f, 1.0f};           // local axis of the last joint that looks at the target
    float weight{1.0f};                   // initial weight [0, 1], live one is in Modifier::blend
    float max_angle{70.0f};               // degrees
    float fade_angle{40.0f};              // degrees
    float smooth{10.0f};
  };

  struct Desc {
    std::string_view head{};
    uint32_t length{3};                   // ancestors sharing the rotation
    Params params{};
  };

  struct Aim {
    vec3 origin{};
    vec3 direction{};
  };

  /* Null if the chain does not exist in this skin. The target starts straight ahead of the head. */
  [[nodiscard]]
  static std::unique_ptr<LookAt> Create(
    entt::registry const& reg,
    component::Skin const& skin,
    Desc const& desc
  );

  LookAt() : Modifier(kKind) {}

  void solve(ModifierContext const& ctx) override;

  /* Where the head looks right now. */
  [[nodiscard]]
  std::optional<Aim> currentAim(entt::registry const& reg, component::Skin const& skin) const;

 public:
  std::vector<Link> links{};              // root-most first, the last one aims
  vec3 target{};                          // world space
  Params params{};
  vec3 direction{};                       // smoothed world aim direction
  bool has_direction{false};
};

} // namespace "ecs"

/* -------------------------------------------------------------------------- */

#endif // AER_ECS_ANIMATION_MODIFIERS_LOOK_AT_H_