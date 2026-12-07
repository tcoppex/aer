#ifndef AER_WORLD_RAGDOLL_RAGDOLL_COMPONENTS_H_
#define AER_WORLD_RAGDOLL_RAGDOLL_COMPONENTS_H_

#include <vector>

#include "entt/entt.hpp"

#include "aer/core/common.h"
#include "aer/world/physics/physics_types.h"

/* -------------------------------------------------------------------------- */

//
// Ragdoll Components
//

namespace ecs::component {

/* Physics proxy of a skinned instance, on the instance root.
 * Runtime state owned by the RagdollSystem (do not add it by hand). */
struct Ragdoll {
  struct Bone {
    physics::BodyId body{physics::kInvalidBodyId};
    entt::entity joint{entt::null};     // joint driving the bone (its start)
    entt::entity end{entt::null};       // joint at the far end (null for a leaf)
    mat4 offset{lina::identity};        // body frame, relative to the joint frame
    int parent{-1};                     // index in `bones` (always lower), -1 for a root

    physics::JointDesc joint_type{physics::SwingTwistJoint{}};   // to the parent bone
    vec3 bend_axis{1.0f, 0.0f, 0.0f};                            // hinge axis, joint space

    // Last two poses of the kinematic body, to estimate its velocity.
    physics::BodyPose target{};
    physics::BodyPose previous{};
  };

  std::vector<Bone> bones{};            // parents first
  physics::CollisionGroupId group{physics::kInvalidCollisionGroupId};
  bool active{false};                   // simulated, the joints follow the bodies
};

} // namespace "ecs::component"

/* -------------------------------------------------------------------------- */

#endif // AER_WORLD_RAGDOLL_RAGDOLL_COMPONENTS_H_