#include "aer/world/animation/ik_states.h"

#include <cmath>

/* -------------------------------------------------------------------------- */

namespace animation {

void WeightRamp::set(float weight, float blend_seconds) {
  if (blend_seconds > 0.0f) {
    if (target == weight) {
      return;
    }
    target = weight;
    rate = std::abs(weight - applied) / blend_seconds;
  } else {
    target = weight;
    applied = weight;
    rate = 0.0f;
  }
}

// ----------------------------------------------------------------------------

void WeightRamp::step(float dt) {
  if (applied == target) {
    return;
  }
  if (rate <= 0.0f) {
    applied = target;
    return;
  }
  float const delta = target - applied;
  float const increment = rate * dt;
  applied = (std::abs(delta) <= increment)
          ? target
          : applied + std::copysign(increment, delta);
}


} // namespace animation

/* -------------------------------------------------------------------------- */