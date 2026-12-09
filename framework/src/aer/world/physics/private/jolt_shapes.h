#ifndef AER_WORLD_PHYSICS_PRIVATE_JOLT_SHAPES_H_
#define AER_WORLD_PHYSICS_PRIVATE_JOLT_SHAPES_H_

#include "aer/world/physics/physics_types.h"
#include "aer/world/physics/private/jolt.h"

/* -------------------------------------------------------------------------- */

namespace physics {

[[nodiscard]]
JPH::ShapeRefC CreateShape(ShapeDesc const& desc, float density);

} // namespace "physics"

/* -------------------------------------------------------------------------- */

#endif // AER_WORLD_PHYSICS_PRIVATE_JOLT_SHAPES_H_
