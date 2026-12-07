#ifndef AER_CORE_MATH_RAY_H_
#define AER_CORE_MATH_RAY_H_

#include "aer/core/math/math.h"

struct Ray {
  vec3 origin{};
  vec3 direction{};
};

#endif // AER_CORE_MATH_RAY_H_