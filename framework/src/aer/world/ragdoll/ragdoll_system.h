#ifndef AER_WORLD_RAGDOLL_RAGDOLL_SYSTEM_H_
#define AER_WORLD_RAGDOLL_RAGDOLL_SYSTEM_H_

#include <optional>
#include <span>
#include <string_view>

#include "entt/entt.hpp"

#include "aer/core/common.h"
#include "aer/world/physics/simulation.h"

/* -------------------------------------------------------------------------- */

namespace ecs {

class Hierarchy;
class AnimationSystem;

/* A bone is the capsule going from the joint `joint` to the joint `child`.
 * (the views only need to live during RagdollSystem::create) */
struct BoneDesc {
  std::string_view joint{};     // where the bone starts
  std::string_view child{};     // where it ends (below `joint`), empty = leaf
  std::string_view parent{};    // joint of the parent bone (an ancestor), empty = deduced
  vec3  leaf_dir{};             // leaf only, in joint space, zero = continue the parent -> joint direction
  float length{0.1f};           // leaf only
  float radius{0.05f};
  float density{1000.0f};       // kg/m^3

  /* Joint to the parent bone, the limits are centered on the pose at activation. */
  physics::JointDesc joint_type{physics::SwingTwistJoint{}};
  vec3  bend_axis{1.0f, 0.0f, 0.0f};    // hinge only, in joint space
};

//
//    RagdollSystem
//
//  Physics bodies following the joints of a skinned instance, until activated.
//
//  A frame is:
//      animation.preUpdate()    the joints get their animated local transforms
//      preStep(elapsed_time)    kinematic bodies follow the joints
//      physics.update()         the world steps
//      postStep()               active bodies write their pose back into the joints
//      Hierarchy::update()      compute global transforms
//
class RagdollSystem {
 public:
  static constexpr float kMaxDeltaTime = 0.1f;

  // Bounds on the velocity a body inherits from the animation when activated.
  static constexpr float kMaxInheritedLinearSpeed  = 15.0f;   // m/s
  static constexpr float kMaxInheritedAngularSpeed = 30.0f;   // rad/s

 public:
  RagdollSystem() = default;
  ~RagdollSystem() { release(); }

  // (the registry keeps a pointer to this instance)
  RagdollSystem(RagdollSystem const&) = delete;
  RagdollSystem& operator=(RagdollSystem const&) = delete;

  void setup(
    Hierarchy& scene,
    physics::Simulation& simulation,
    AnimationSystem& animation
  );

  void release();

  /* Builds a kinematic capsule per bone on the first skin of the instance, at its current pose.
   * Returns false (and creates nothing) if a joint is missing, the bone list is inconsistent,
   * the instance is scaled or it already has a ragdoll. */
  bool create(entt::entity instance_root, std::span<BoneDesc const> bones);

  /* Removes the ragdoll (the instance is kept, its animation drives it again). */
  void destroy(entt::entity instance_root);

  /* Joints between the bones, dynamic bodies carrying the velocity of the animation, and
   * the animation stops driving the joints. All or nothing.
   * Returns false if there is no ragdoll or it is already active. */
  bool activate(entt::entity instance_root);

  [[nodiscard]]
  bool isActive(entt::entity instance_root) const;

  /* Moves the kinematic bodies to the pose of their joints. */
  void preStep(float elapsed_time);

  /* Writes the active bodies into their joints. */
  void postStep();

 private:
  void onRagdollDestroyed(entt::registry& registry, entt::entity e);

 private:
  Hierarchy* scene_{};
  physics::Simulation* simulation_{};
  AnimationSystem* animation_{};

  std::optional<float> last_elapsed_time_{};
  float last_dt_{0.0f};
};

} // namespace "ecs"

/* -------------------------------------------------------------------------- */

#endif // AER_WORLD_RAGDOLL_RAGDOLL_SYSTEM_H_