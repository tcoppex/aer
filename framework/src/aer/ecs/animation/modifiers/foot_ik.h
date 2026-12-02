#ifndef AER_ECS_ANIMATION_MODIFIERS_FOOT_IK_H_
#define AER_ECS_ANIMATION_MODIFIERS_FOOT_IK_H_

#include <memory>
#include <string_view>
#include <vector>

#include "entt/entt.hpp"

#include "aer/ecs/animation/modifiers/modifier.h"
#include "aer/ecs/animation/modifiers/two_bone_ik.h"

/* -------------------------------------------------------------------------- */

namespace ecs {

/* Places the feet of a character on the ground: probes below each foot, drives its leg
 * toward the ground height, lowers the pelvis when a foot is pushed under the animation,
 * then tilts the soles to the ground normal. Needs the system's ground query. */
struct FootIK final : Modifier {
  static constexpr ModifierKind kKind = ModifierKind::FootIK;

  struct Params {
    float ankle_height{0.0f};     // negative = measured from the pose on the first frame
    float probe_height{0.5f};
    float probe_depth{0.5f};
    float blend_height{0.15f};
    float smooth{12.0f};
    bool align{true};
    float max_angle{36.0f};       // degrees
  };

  struct Desc {
    std::vector<std::string_view> feet{};   // end joint (ankle) of each leg
    std::string_view pelvis{};              // empty = parent of the first leg's root
    float weight{1.0f};
    Params params{};
  };

  struct Leg {
    std::unique_ptr<TwoBoneIK> ik{};        // owned, solved by the foot
    float offset{0.0f};                     // smoothed height change of the ground (m)
    vec3 normal{0.0f, 1.0f, 0.0f};          // smoothed ground normal
    float planted{0.0f};
  };

  /* Null if a leg or the pelvis is invalid for this skin. */
  [[nodiscard]]
  static std::unique_ptr<FootIK> Create(
    entt::registry const& reg,
    component::Skin const& skin,
    Desc const& desc
  );

  FootIK() : Modifier(kKind) {}

  void prepare(ModifierContext const& ctx) override;

  void solve(ModifierContext const& ctx) override;

  void finalize(ModifierContext const& ctx) override;

  void setParams(Params const& desc);

 public:
  std::vector<Leg> legs{};
  uint32_t pelvis{kInvalidIndexU32};        // joint index, ancestor of the legs' roots
  float pelvis_offset{0.0f};                // smoothed vertical offset (<= 0)
  Params params{};

 private:
  bool active_{false};                      // prepare() updated the leg targets this frame
};

} // namespace "ecs"

/* -------------------------------------------------------------------------- */

#endif // AER_ECS_ANIMATION_MODIFIERS_FOOT_IK_H_
