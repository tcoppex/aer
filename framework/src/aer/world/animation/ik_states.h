#ifndef AER_WORLD_ANIMATION_IK_STATES_H_
#define AER_WORLD_ANIMATION_IK_STATES_H_

#include <functional>
#include <vector>

#include "aer/core/common.h"

// [might end up in ecs/animation, as the current sole consummer]

/* -------------------------------------------------------------------------- */

namespace animation {

// [TODO? make it non linear]
/* Blend weight [0, 1] of a solver, optionally faded over time. */
struct WeightRamp {
  float target{1.0f};     // requested weight
  float applied{1.0f};    // weight used by the solver, moves toward `target`
  float rate{0.0f};       // weight units per second (0 = immediate)

  /* Set the target, reached immediately or linearly over `blend_seconds`. */
  void set(float weight, float blend_seconds);

  /* Advance the fade by `dt` seconds. */
  void step(float dt);
};

// ----------------------------------------------------------------------------

struct CollisionHit {
  vec3 position{};
  vec3 normal{0.0f, 1.0f, 0.0f};
};

using CollisionQuery = std::function<
  bool(vec3 const& origin, float max_distance, CollisionHit& hit)
>;

} // namespace animation

/* -------------------------------------------------------------------------- */

#endif // AER_WORLD_ANIMATION_IK_STATES_H_