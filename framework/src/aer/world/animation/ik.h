#ifndef AER_WORLD_ANIMATION_IK_H_
#define AER_WORLD_ANIMATION_IK_H_

#include <optional>
#include <span>

#include "aer/core/common.h"

/* -------------------------------------------------------------------------- */

namespace animation {

struct TwoBoneIKResult {
  quat root{lina::identity};
  quat mid{lina::identity};
  bool reached{false};
};

/* Solve a two-bone chain (root -> mid -> end) from its world space positions.
 * With a `pole`, the mid joint is rotated about the root -> target axis so it points
 * toward it (the bend plane contains root, target and pole). */
[[nodiscard]]
TwoBoneIKResult SolveTwoBoneIK(
  vec3 const& root,
  vec3 const& mid,
  vec3 const& end,
  vec3 const& target,
  std::optional<vec3> const& pole = std::nullopt
);

// ----------------------------------------------------------------------------

struct FABRIKParams {
  uint32_t max_iterations{16u};
  float tolerance{1.0e-3f};                 // end to target distance considered solved (m)
};

struct FABRIKResult {
  bool reached{false};                      // the end is within tolerance of the target
  uint32_t iterations{0u};
};

struct FABRIKLimit {
  float max_angle{lina::kPi};               // radians, swing from the reference direction (pi = free)
  bool hinge{false};                        // keep the animated bend plane, never fold backward
};

/* Solve an N-joint chain (root-most first) in place, from its world space positions.
 * Bone lengths are kept and the root does not move. A target out of reach straightens
 * the chain toward it. With a `pole` (3+ joints), the interior joints are twisted about the
 * root -> end axis so the joint farthest from it faces the pole.
 * `limits` are enforced on the final pose, so the end may stop short of the target. */
[[nodiscard]]
FABRIKResult SolveFABRIK(
  std::span<vec3> positions,
  vec3 const& target,
  FABRIKParams const& params = {},
  std::optional<vec3> const& pole = std::nullopt,
  std::span<FABRIKLimit const> limits = {}
);

void ComputeChainDeltas(
  std::span<vec3 const> from,
  std::span<vec3 const> to,
  std::span<quat> deltas
);

// ----------------------------------------------------------------------------

/* Direction a look-at ends up with, from the current aim toward the desired direction (both unit).
 * The swing is limited to `max_angle` then fades back to zero over `fade_angle`.
 * Angles in radians. */
[[nodiscard]]
vec3 LimitLookDirection(
  vec3 const& current,
  vec3 const& target,
  float max_angle,
  float fade_angle
);

} // namespace animation

/* -------------------------------------------------------------------------- */

#endif // AER_WORLD_ANIMATION_IK_H_