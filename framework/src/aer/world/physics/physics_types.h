#ifndef AER_WORLD_PHYSICS_PHYSICS_TYPES_H_
#define AER_WORLD_PHYSICS_PHYSICS_TYPES_H_

#include <chrono>
#include <functional>
#include <variant>

#include "aer/core/common.h"

/* -------------------------------------------------------------------------- */

namespace physics {

struct SimulationSettings {
  static constexpr uint32_t kDefaultMaxBodies{10240u};

  uint32_t max_body_pairs{1u << 16u};
  uint32_t max_bodies{kDefaultMaxBodies};
  uint32_t max_contact_constraints{kDefaultMaxBodies};
  size_t temp_allocator_size{kDefaultMaxBodies * 1024u};
  int32_t worker_threads{-1};
  vec3 gravity{0.0f, -9.81f, 0.0f};

  /* Fixed simulation step (seconds) used by Simulation::update. */
  float fixed_timestep{1.0f / 60.0f};

  uint32_t max_substeps{4u};
};

// ----------------------------------------------------------------------------

struct DebugOptions {
  bool enabled{false};
  bool shapes{true};
  bool bounding_boxes{false};
  bool centers_of_mass{false};
  bool velocities{false};
  bool constraints{false};
  bool sleeping_colors{false};
  bool depth_test{false};
  float line_width{1.0f};
};

/* Receives the debug segments of a world, colors are linear RGB. */
using DebugLineFn = std::function<void(vec3 const& a, vec3 const& b, vec3 const& color)>;

using Clock = std::chrono::steady_clock;

[[nodiscard]] inline
float ElapsedMs(Clock::time_point t0) noexcept {
  return std::chrono::duration<float, std::milli>(Clock::now() - t0).count();
}

/* Per frame measures of the physics (updated by PhysicsSystem and Renderer). */
struct Stats {
  float update_ms{0.0f};          // fixed steps of the frame (0 on frames without any)
  float update_peak_ms{0.0f};     // peak of `update_ms`, decaying
  float writeback_ms{0.0f};       // transforms written back into the scene
  float debug_ms{0.0f};           // debug overlay submission
  uint32_t steps{0u};             // fixed steps run this frame
  uint32_t active_bodies{0u};
  uint32_t debug_lines{0u};
};

// ----------------------------------------------------------------------------

using BodyId = uint32_t;
inline constexpr BodyId kInvalidBodyId{kInvalidIndexU32};

using CollisionGroupId = uint32_t;
inline constexpr CollisionGroupId kInvalidCollisionGroupId{kInvalidIndexU32};

using ConstraintId = uint32_t;
inline constexpr ConstraintId kInvalidConstraintId{kInvalidIndexU32};

enum class MotionType : uint8_t {
  Static,     // never moves
  Kinematic,  // moved by the user, pushes dynamic bodies
  Dynamic,    // fully simulated
};

/* How well a moving body detects collisions at high velocity. */
enum class MotionQuality : uint8_t {
  Discrete,     // cheapest (but fast bodies can pass through thin bodies)
  Continuous,   // costlier
};

// ----------------------------------------------------------------------------

struct BoxShape {
  vec3 half_extents{0.5f, 0.5f, 0.5f};
};

struct SphereShape {
  float radius{0.5f};
};

struct CapsuleShape {
  float half_height{0.5f};
  float radius{0.25f};
};

using ShapeDesc = std::variant<BoxShape, SphereShape, CapsuleShape>;

// ----------------------------------------------------------------------------

struct BodyDesc {
  ShapeDesc         shape{BoxShape{}};
  MotionType        motion{MotionType::Dynamic};
  MotionQuality     quality{MotionQuality::Discrete};
  vec3              position{};
  quat              rotation{lina::identity};
  vec3              linear_velocity{};
  float             friction{0.5f};
  float             restitution{0.0f};
  float             density{1000.0f};                           // kg/m^3, ignored for static
  CollisionGroupId  collision_group{kInvalidCollisionGroupId};  // none = collides with everything
  uint32_t          collision_member{0u};                       // index of the body in its group
  uint64_t          user_data{0u};
};

struct BodyPose {
  vec3 position{};
  quat rotation{lina::identity};
};

struct SweepHit {
  BodyId body{kInvalidBodyId};
  float  fraction{0.0f};    // along the displacement (0 = touching)
};

// ----------------------------------------------------------------------------

/* Joint limits are angles in radians, relative to the pose the two bodies
 * have when the constraint is created. */

struct FixedJoint {};

struct HingeJoint {
  float min_angle{-0.5f};   // in [-pi, 0]
  float max_angle{0.5f};    // in [0, pi]
};

struct SwingTwistJoint {
  float max_swing{0.5f};    // half cone angle, in [0, pi]
  float min_twist{-0.3f};   // in [-pi, 0]
  float max_twist{0.3f};    // in [0, pi]
};

using JointDesc = std::variant<FixedJoint, HingeJoint, SwingTwistJoint>;

struct ConstraintDesc {
  BodyId body1{kInvalidBodyId};
  BodyId body2{kInvalidBodyId};
  vec3 anchor{};
  vec3 axis{0.0f, 1.0f, 0.0f};      // hinge axis / twist axis
  vec3 normal{1.0f, 0.0f, 0.0f};    // hinge reference / swing plane (made perpendicular to `axis`)
  JointDesc joint{FixedJoint{}};
};

} // namespace "physics"

/* -------------------------------------------------------------------------- */

#endif // AER_WORLD_PHYSICS_PHYSICS_TYPES_H_
