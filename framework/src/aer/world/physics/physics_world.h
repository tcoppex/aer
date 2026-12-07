#ifndef AER_WORLD_PHYSICS_PHYSICS_WORLD_H_
#define AER_WORLD_PHYSICS_PHYSICS_WORLD_H_

#include <memory>
#include <vector>

#include "aer/core/common.h"
#include "aer/world/physics/physics_types.h"

/* -------------------------------------------------------------------------- */

namespace physics {

class PhysicsWorld {
 public:
  PhysicsWorld();
  ~PhysicsWorld();

  PhysicsWorld(PhysicsWorld const&) = delete;
  PhysicsWorld& operator=(PhysicsWorld const&) = delete;

  bool init(WorldSettings const& settings = {});
  void release();

  [[nodiscard]]
  bool is_valid() const noexcept {
    return impl_ != nullptr;
  }

  // --- Simulation ---

  /* Advance by a frame time: runs 0..max_substeps fixed steps.
   * Returns the number of steps taken. */
  uint32_t update(float frame_dt);

  /* Advance by exactly `dt` seconds (no accumulator). */
  void step(float dt, int collision_steps = 1);

  /* Fraction [0, 1) of a fixed step left in the accumulator (for render interpolation). */
  [[nodiscard]]
  float alpha() const;

  void submitDebugDraw(
    vec3 const& camera_position,
    DebugOptions const& options,
    DebugLineFn const& sink
  );

  void set_gravity(vec3 const& gravity);

  [[nodiscard]]
  vec3 gravity() const;

  // --- Bodies ---

  [[nodiscard]]
  BodyId createBody(BodyDesc const& desc);

  void destroyBody(BodyId id);

  [[nodiscard]]
  uint32_t body_count() const;

  /* Bodies currently simulated (not sleeping). */
  [[nodiscard]]
  uint32_t active_body_count() const;

  [[nodiscard]]
  BodyPose bodyPose(BodyId id) const;

  /* Teleport a body (wakes it up). */
  void setBodyPose(BodyId id, vec3 const& position, quat const& rotation);

  /* Sets the pose a kinematic body reaches during the next simulation step.
   * It is moved with a velocity, so it pushes the dynamic bodies it meets.
   * Ignored for other motion types. */
  void moveKinematic(BodyId id, vec3 const& position, quat const& rotation);

  /* Switches a body between Kinematic and Dynamic (a body created Static cannot change). */
  void setMotionType(BodyId id, MotionType motion);

  [[nodiscard]]
  vec3 linearVelocity(BodyId id) const;

  void setLinearVelocity(BodyId id, vec3 const& velocity);

  [[nodiscard]]
  vec3 angularVelocity(BodyId id) const;

  void setAngularVelocity(BodyId id, vec3 const& velocity);

  /* Instant velocity change applied at the center of mass (kg.m/s). */
  void addImpulse(BodyId id, vec3 const& impulse);

  [[nodiscard]]
  bool isActive(BodyId id) const;

  [[nodiscard]]
  uint64_t userData(BodyId id) const;

  // --- Queries ---

  /* Casts the shape of a body along `displacement` and returns the bodies
   * it would meet, nearest first. */
  [[nodiscard]]
  std::vector<SweepHit> sweepBody(
    BodyId id,
    vec3 const& displacement,
    float margin = 0.0f
  ) const;

  // --- Constraints ---

  /* Joins two existing bodies, the limits are centered on the pose they have
   * right now. Returns kInvalidConstraintId on failure. */
  [[nodiscard]]
  ConstraintId createConstraint(ConstraintDesc const& desc);

  void destroyConstraint(ConstraintId id);

  [[nodiscard]]
  uint32_t constraint_count() const;

  // --- Collision groups ---

  /* Members never collide with each other until enabled, while bodies of other
   * groups (or without group) collide. */
  [[nodiscard]]
  CollisionGroupId createCollisionGroup(uint32_t member_count);

  void setGroupCollision(
    CollisionGroupId group,
    uint32_t member_a,
    uint32_t member_b,
    bool enabled
  );

  /* Bodies still in the group keep its rules. */
  void destroyCollisionGroup(CollisionGroupId group);

 private:
  void removeConstraintsOf(BodyId id);

  struct Impl;
  std::unique_ptr<Impl> impl_{};
};

} // namespace "physics"

/* -------------------------------------------------------------------------- */

#endif // AER_WORLD_PHYSICS_PHYSICS_WORLD_H_