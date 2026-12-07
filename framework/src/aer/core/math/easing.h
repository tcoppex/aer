#ifndef AER_CORE_MATH_EASING_H_
#define AER_CORE_MATH_EASING_H_

#include <cstdint>
#include <algorithm> //

#include "aer/core/math/math.h"

/* -------------------------------------------------------------------------- */

namespace animation {

enum class Easing : uint8_t {
  Linear,
  SmoothStep,
  SmootherStep,
  EaseIn,
  EaseOut,
};

/* Easing curve mapping t in [0, 1] to [0, 1] (t is clamped). */
[[nodiscard]]
inline float Ease(Easing easing, float t) {
  t = std::clamp(t, 0.0f, 1.0f);
  switch (easing) {
    case Easing::Linear:       return t;
    case Easing::SmoothStep:   return t * t * (3.0f - 2.0f * t);
    case Easing::SmootherStep: return t * t * t * (t * (6.0f * t - 15.0f) + 10.0f);
    case Easing::EaseIn:       return t * t;
    case Easing::EaseOut:      return 1.0f - (1.0f - t) * (1.0f - t);
  }
  return t;
}

} // namespace "animation"

/* -------------------------------------------------------------------------- */

#endif // AER_CORE_MATH_EASING_H_