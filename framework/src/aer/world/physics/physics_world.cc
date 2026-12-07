#include "aer/world/physics/physics_world.h"

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <algorithm>
#include <map>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <variant>

#include "aer/world/physics/private/jolt.h"
#include "aer/world/physics/private/jolt_layers.h"
#include "aer/world/physics/private/jolt_shapes.h"
#include "aer/world/physics/private/jolt_debug_renderer.h"

#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>
#include <Jolt/Physics/Constraints/TwoBodyConstraint.h>
#include <Jolt/Physics/Collision/GroupFilterTable.h>

/* -------------------------------------------------------------------------- */

namespace physics {

namespace {

int g_runtime_refs = 0;

#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 1, 2)))
#endif
void TraceImpl(char const* fmt, ...) {
  char buffer[1024];
  va_list args;
  va_start(args, fmt);
  std::vsnprintf(buffer, sizeof(buffer), fmt, args);
  va_end(args);
  HLOGD("[jolt] {}", buffer);
}

#ifdef JPH_ENABLE_ASSERTS
bool AssertFailedImpl(char const* expr, char const* msg, char const* file, JPH::uint line) {
  HLOGE("[jolt] assert {}:{} ({}) {}", file, line, expr, msg ? msg : "");
  return true;
}
#endif

void AcquireRuntime() {
  if (g_runtime_refs++ > 0) {
    return;
  }
  JPH::RegisterDefaultAllocator();
  JPH::Trace = TraceImpl;
#ifdef JPH_ENABLE_ASSERTS
  JPH::AssertFailed = AssertFailedImpl;
#endif
  JPH::Factory::sInstance = new JPH::Factory();
  JPH::RegisterTypes();
}

void ReleaseRuntime() {
  if (--g_runtime_refs > 0) {
    return;
  }
  JPH::UnregisterTypes();
  delete JPH::Factory::sInstance;
  JPH::Factory::sInstance = nullptr;
}

int ResolveWorkerThreads(int requested) {
  if (requested >= 0) {
    return requested;
  }
  auto const hw = static_cast<int>(std::thread::hardware_concurrency());
  return std::max(hw - 1, 0);
}

JPH::EMotionType ToJolt(MotionType motion) {
  switch (motion) {
    case MotionType::Static:    return JPH::EMotionType::Static;
    case MotionType::Kinematic: return JPH::EMotionType::Kinematic;
    case MotionType::Dynamic:   return JPH::EMotionType::Dynamic;
  }
  return JPH::EMotionType::Static;
}

JPH::EMotionQuality ToJolt(MotionQuality quality) {
  return (quality == MotionQuality::Continuous) ? JPH::EMotionQuality::LinearCast
                                                : JPH::EMotionQuality::Discrete;
}

/* Unit axis and a normal made perpendicular to it. */
struct JointFrame {
  JPH::Vec3 axis;
  JPH::Vec3 normal;
};

JointFrame MakeJointFrame(vec3 const& axis, vec3 const& normal) {
  vec3 const a = lina::normalize(axis);
  vec3 n = normal - lina::dot(normal, a) * a;
  n = (lina::length(n) > 1e-4f) ? lina::normalize(n) : lina::any_perpendicular(a);
  return { physics::ToJolt(a), physics::ToJolt(n) };
}

/* Both bodies get the same world frame, so the joint starts at rest. */
JPH::TwoBodyConstraint* BuildConstraint(
  ConstraintDesc const& desc,
  JPH::Body& body1,
  JPH::Body& body2
) {
  auto const anchor = physics::ToJolt(desc.anchor);
  auto const frame  = MakeJointFrame(desc.axis, desc.normal);

  return std::visit([&](auto const& joint) -> JPH::TwoBodyConstraint* {
    using T = std::decay_t<decltype(joint)>;

    if constexpr (std::is_same_v<T, FixedJoint>)
    {
      JPH::FixedConstraintSettings s;
      s.mSpace = JPH::EConstraintSpace::WorldSpace;
      s.mAutoDetectPoint = false;
      s.mPoint1 = s.mPoint2 = anchor;
      return s.Create(body1, body2);
    }
    else if constexpr (std::is_same_v<T, HingeJoint>)
    {
      JPH::HingeConstraintSettings s;
      s.mSpace = JPH::EConstraintSpace::WorldSpace;
      s.mPoint1 = s.mPoint2 = anchor;
      s.mHingeAxis1  = s.mHingeAxis2  = frame.axis;
      s.mNormalAxis1 = s.mNormalAxis2 = frame.normal;
      s.mLimitsMin = std::clamp(joint.min_angle, -JPH::JPH_PI, 0.0f);
      s.mLimitsMax = std::clamp(joint.max_angle, 0.0f, JPH::JPH_PI);
      return s.Create(body1, body2);
    }
    else
    {
      JPH::SwingTwistConstraintSettings s;
      s.mSpace = JPH::EConstraintSpace::WorldSpace;
      s.mPosition1 = s.mPosition2 = anchor;
      s.mTwistAxis1 = s.mTwistAxis2 = frame.axis;
      s.mPlaneAxis1 = s.mPlaneAxis2 = frame.normal;
      s.mNormalHalfConeAngle = s.mPlaneHalfConeAngle = std::clamp(joint.max_swing, 0.0f, JPH::JPH_PI);
      s.mTwistMinAngle = std::clamp(joint.min_twist, -JPH::JPH_PI, 0.0f);
      s.mTwistMaxAngle = std::clamp(joint.max_twist, 0.0f, JPH::JPH_PI);
      return s.Create(body1, body2);
    }
  }, desc.joint);
}

} // namespace

/* -------------------------------------------------------------------------- */

struct PhysicsWorld::Impl {
  struct ConstraintEntry {
    JPH::Ref<JPH::TwoBodyConstraint> constraint{};
    BodyId body1{kInvalidBodyId};
    BodyId body2{kInvalidBodyId};
  };

  struct CollisionGroup {
    JPH::Ref<JPH::GroupFilterTable> table{};
    uint32_t member_count{0u};
  };

  using ConstraintMap     = std::map<ConstraintId, ConstraintEntry>;
  using CollisionGroupMap = std::map<CollisionGroupId, CollisionGroup>;
  using BodyPoseMap       = std::unordered_map<BodyId, BodyPose>;

  Impl(WorldSettings const& s, int worker_threads)
    : settings(s)
    , temp_allocator(s.temp_allocator_size)
    , job_system(
        static_cast<JPH::uint>(JPH::cMaxPhysicsJobs),
        static_cast<JPH::uint>(JPH::cMaxPhysicsBarriers),
        worker_threads
      )
  {}

  [[nodiscard]]
  JPH::BodyInterface& bodies() {
    return system.GetBodyInterface();
  }

  [[nodiscard]]
  JPH::BodyInterface const& bodies() const {
    return system.GetBodyInterface();
  }

  WorldSettings                     settings;
  float                             accumulator{0.0f};

  // The layer interfaces must outlive `system`.
  layers::BroadPhaseLayerMapping    bp_layers{};
  layers::ObjectVsBroadPhaseFilter  object_vs_bp{};
  layers::ObjectPairFilter          object_pair{};

  JPH::TempAllocatorImpl            temp_allocator;
  JPH::JobSystemThreadPool          job_system;
  JPH::PhysicsSystem                system{};

  ConstraintMap                     constraints{};
  ConstraintId                      next_constraint_id{0u};

  CollisionGroupMap                 groups{};
  CollisionGroupId                  next_group_id{0u};

  BodyPoseMap                       kinematic_targets{};

#ifdef JPH_DEBUG_RENDERER
  // Created on the first drawDebug call.
  std::unique_ptr<DebugLineRenderer> debug_renderer{};
#endif
};

// ----------------------------------------------------------------------------

PhysicsWorld::PhysicsWorld() = default;

PhysicsWorld::~PhysicsWorld() {
  release();
}

// ----------------------------------------------------------------------------

bool PhysicsWorld::init(WorldSettings const& settings) {
  if (impl_) {
    HLOGW("PhysicsWorld is already initialized.");
    return true;
  }

  if (settings.fixed_timestep <= 0.0f || settings.max_substeps == 0u) {
    HLOGE("[physics] invalid fixed timestep settings.");
    return false;
  }

  AcquireRuntime();

  auto const threads = ResolveWorkerThreads(settings.worker_threads);
  impl_ = std::make_unique<Impl>(settings, threads);

  impl_->system.Init(
    settings.max_bodies,
    0u,
    settings.max_body_pairs,
    settings.max_contact_constraints,
    impl_->bp_layers,
    impl_->object_vs_bp,
    impl_->object_pair
  );
  impl_->system.SetGravity(ToJolt(settings.gravity));

  LOGD(
    "Jolt {}.{}.{} ready ({} worker threads, {} max bodies).",
    JPH_VERSION_MAJOR, JPH_VERSION_MINOR, JPH_VERSION_PATCH,
    threads, settings.max_bodies
  );
  return true;
}

// ----------------------------------------------------------------------------

void PhysicsWorld::release() {
  if (!impl_) {
    return;
  }
  impl_.reset();
  ReleaseRuntime();
}

// ----------------------------------------------------------------------------

uint32_t PhysicsWorld::update(float frame_dt) {
  if (!impl_) {
    return 0u;
  }

  auto const& s = impl_->settings;
  auto& accumulator = impl_->accumulator;

  accumulator += std::max(frame_dt, 0.0f);

  uint32_t steps = 0u;
  while (accumulator >= s.fixed_timestep && steps < s.max_substeps) {
    step(s.fixed_timestep);
    accumulator -= s.fixed_timestep;
    ++steps;
  }

  // Too far behind: drop the backlog instead of chasing it.
  if (accumulator >= s.fixed_timestep) {
    accumulator = std::fmod(accumulator, s.fixed_timestep);
  }
  return steps;
}

// ----------------------------------------------------------------------------

void PhysicsWorld::step(float dt, int collision_steps) {
  if (!impl_ || dt <= 0.0f) {
    return;
  }

  // Kinematic bodies reach their target during this step.
  auto& bodies = impl_->bodies();
  for (auto it = impl_->kinematic_targets.begin(); it != impl_->kinematic_targets.end();) {
    auto const body_id = ToJolt(it->first);
    if (bodies.GetMotionType(body_id) != JPH::EMotionType::Kinematic) {
      it = impl_->kinematic_targets.erase(it);   // switched, or destroyed
      continue;
    }
    bodies.MoveKinematic(
      body_id,
      ToJolt(it->second.position),
      ToJolt(it->second.rotation),
      dt
    );
    ++it;
  }

  auto const error = impl_->system.Update(
    dt, collision_steps, &impl_->temp_allocator, &impl_->job_system
  );
  if (error != JPH::EPhysicsUpdateError::None) {
    HLOGW("Jolt update error flags: {}", static_cast<uint32_t>(error));
  }
}

// ----------------------------------------------------------------------------

float PhysicsWorld::alpha() const {
  return impl_ ? impl_->accumulator / impl_->settings.fixed_timestep : 0.0f;
}

// ----------------------------------------------------------------------------

void PhysicsWorld::submitDebugDraw(
  vec3 const& camera_position,
  DebugOptions const& options,
  DebugLineFn const& sink
) {
#ifdef JPH_DEBUG_RENDERER
  if (!impl_ || !sink) {
    return;
  }

  if (!impl_->debug_renderer) {
    impl_->debug_renderer = std::make_unique<DebugLineRenderer>();
  }
  auto& renderer = *impl_->debug_renderer;
  renderer.SetCameraPos(ToJolt(camera_position));
  renderer.begin(&sink);

  JPH::BodyManager::DrawSettings settings;
  settings.mDrawShape                 = options.shapes;
  settings.mDrawShapeWireframe        = true;
  settings.mDrawShapeColor            = options.sleeping_colors
                                      ? JPH::BodyManager::EShapeColor::SleepColor
                                      : JPH::BodyManager::EShapeColor::MotionTypeColor;
  settings.mDrawBoundingBox           = options.bounding_boxes;
  settings.mDrawCenterOfMassTransform = options.centers_of_mass;
  settings.mDrawVelocity              = options.velocities;
  impl_->system.DrawBodies(settings, &renderer);

  if (options.constraints) {
    impl_->system.DrawConstraints(&renderer);
    impl_->system.DrawConstraintLimits(&renderer);
  }

  renderer.end();
#else
  static_cast<void>(camera_position);
  static_cast<void>(options);
  static_cast<void>(sink);
#endif
}

// ----------------------------------------------------------------------------

void PhysicsWorld::set_gravity(vec3 const& gravity) {
  if (impl_) {
    impl_->system.SetGravity(ToJolt(gravity));
  }
}

// ----------------------------------------------------------------------------

vec3 PhysicsWorld::gravity() const {
  return impl_ ? FromJolt(impl_->system.GetGravity()) : vec3{};
}

// ----------------------------------------------------------------------------

BodyId PhysicsWorld::createBody(BodyDesc const& desc) {
  if (!impl_) {
    return kInvalidBodyId;
  }

  auto const shape = CreateShape(desc.shape, desc.density);
  if (!shape) {
    return kInvalidBodyId;
  }

  bool const is_static = (desc.motion == MotionType::Static);

  JPH::BodyCreationSettings settings(
    shape.GetPtr(),
    ToJolt(desc.position),
    ToJolt(desc.rotation),
    ToJolt(desc.motion),
    is_static ? layers::kStatic : layers::kMoving
  );
  settings.mMotionQuality  = ToJolt(desc.quality);
  settings.mLinearVelocity = ToJolt(desc.linear_velocity);
  settings.mFriction       = desc.friction;
  settings.mRestitution    = desc.restitution;
  settings.mUserData       = desc.user_data;

  if (desc.collision_group != kInvalidCollisionGroupId) {
    auto const it = impl_->groups.find(desc.collision_group);
    if (it == impl_->groups.end()
     || desc.collision_member >= it->second.member_count) {
      HLOGW("[physics] invalid collision group or member.");
      return kInvalidBodyId;
    }
    settings.mCollisionGroup = JPH::CollisionGroup(
      it->second.table.GetPtr(), desc.collision_group, desc.collision_member
    );
  }

  auto const activation = (desc.motion == MotionType::Dynamic)
                        ? JPH::EActivation::Activate
                        : JPH::EActivation::DontActivate;

  auto const id = impl_->bodies().CreateAndAddBody(settings, activation);
  if (id.IsInvalid()) {
    HLOGW("[physics] no free body slot ({} max).", impl_->settings.max_bodies);
    return kInvalidBodyId;
  }
  return id.GetIndexAndSequenceNumber();
}

// ----------------------------------------------------------------------------

void PhysicsWorld::destroyBody(BodyId id) {
  if (!impl_ || id == kInvalidBodyId) {
    return;
  }
  removeConstraintsOf(id);
  impl_->kinematic_targets.erase(id);
  auto& bodies = impl_->bodies();
  auto const body_id = ToJolt(id);
  if (bodies.IsAdded(body_id)) {
    bodies.RemoveBody(body_id);
  }
  bodies.DestroyBody(body_id);
}

// ----------------------------------------------------------------------------

uint32_t PhysicsWorld::body_count() const {
  return impl_ ? static_cast<uint32_t>(impl_->system.GetNumBodies()) : 0u;
}

// ----------------------------------------------------------------------------

uint32_t PhysicsWorld::active_body_count() const {
  return impl_ ? impl_->system.GetNumActiveBodies(JPH::EBodyType::RigidBody) : 0u;
}

// ----------------------------------------------------------------------------

BodyPose PhysicsWorld::bodyPose(BodyId id) const {
  BodyPose pose{};
  if (impl_ && id != kInvalidBodyId) {
    JPH::RVec3 position;
    JPH::Quat rotation;
    impl_->bodies().GetPositionAndRotation(ToJolt(id), position, rotation);
    pose.position = FromJolt(position);
    pose.rotation = FromJolt(rotation);
  }
  return pose;
}

// ----------------------------------------------------------------------------

void PhysicsWorld::setBodyPose(BodyId id, vec3 const& position, quat const& rotation) {
  if (impl_ && id != kInvalidBodyId) {
    impl_->bodies().SetPositionAndRotation(
      ToJolt(id), ToJolt(position), ToJolt(rotation), JPH::EActivation::Activate
    );
  }
}

// ----------------------------------------------------------------------------

void PhysicsWorld::moveKinematic(BodyId id, vec3 const& position, quat const& rotation) {
  if (impl_ && id != kInvalidBodyId
   && impl_->bodies().GetMotionType(ToJolt(id)) == JPH::EMotionType::Kinematic) {
    impl_->kinematic_targets[id] = BodyPose{position, rotation};
  }
}

// ----------------------------------------------------------------------------

void PhysicsWorld::setMotionType(BodyId id, MotionType motion) {
  if (!impl_ || id == kInvalidBodyId) {
    return;
  }
  auto& bodies = impl_->bodies();
  auto const body_id = ToJolt(id);

  if (motion == MotionType::Static || bodies.GetMotionType(body_id) == JPH::EMotionType::Static) {
    HLOGW("[physics] only Kinematic <-> Dynamic switches are supported.");
    return;
  }
  impl_->kinematic_targets.erase(id);
  bodies.SetMotionType(body_id, ToJolt(motion), JPH::EActivation::Activate);
}

// ----------------------------------------------------------------------------

vec3 PhysicsWorld::angularVelocity(BodyId id) const {
  return (impl_ && id != kInvalidBodyId)
       ? FromJolt(impl_->bodies().GetAngularVelocity(ToJolt(id)))
       : vec3{};
}

// ----------------------------------------------------------------------------

void PhysicsWorld::setAngularVelocity(BodyId id, vec3 const& velocity) {
  if (impl_ && id != kInvalidBodyId) {
    impl_->bodies().SetAngularVelocity(ToJolt(id), ToJolt(velocity));
  }
}

// ----------------------------------------------------------------------------

vec3 PhysicsWorld::linearVelocity(BodyId id) const {
  return (impl_ && id != kInvalidBodyId)
       ? FromJolt(impl_->bodies().GetLinearVelocity(ToJolt(id)))
       : vec3{};
}

// ----------------------------------------------------------------------------

void PhysicsWorld::setLinearVelocity(BodyId id, vec3 const& velocity) {
  if (impl_ && id != kInvalidBodyId) {
    impl_->bodies().SetLinearVelocity(ToJolt(id), ToJolt(velocity));
  }
}

// ----------------------------------------------------------------------------

void PhysicsWorld::addImpulse(BodyId id, vec3 const& impulse) {
  if (impl_ && id != kInvalidBodyId) {
    impl_->bodies().AddImpulse(ToJolt(id), ToJolt(impulse));
  }
}

// ----------------------------------------------------------------------------

bool PhysicsWorld::isActive(BodyId id) const {
  return impl_ && id != kInvalidBodyId && impl_->bodies().IsActive(ToJolt(id));
}

// ----------------------------------------------------------------------------

uint64_t PhysicsWorld::userData(BodyId id) const {
  return (impl_ && id != kInvalidBodyId) ? impl_->bodies().GetUserData(ToJolt(id)) : 0u;
}

// ----------------------------------------------------------------------------

std::vector<SweepHit> PhysicsWorld::sweepBody(
  BodyId id,
  vec3 const& displacement,
  float margin
) const {
  std::vector<SweepHit> hits{};
  if (!impl_ || id == kInvalidBodyId) {
    return hits;
  }

  // The shape and the pose are copied, so the body is not locked during the query.
  JPH::RefConst<JPH::Shape> shape{};
  JPH::RMat44 transform = JPH::RMat44::sIdentity();
  {
    JPH::BodyLockRead lock(impl_->system.GetBodyLockInterface(), ToJolt(id));
    if (!lock.Succeeded()) {
      return hits;
    }
    shape     = lock.GetBody().GetShape();
    transform = lock.GetBody().GetWorldTransform();
  }

  auto const cast = JPH::RShapeCast::sFromWorldTransform(
    shape.GetPtr(), JPH::Vec3::sReplicate(1.0f), transform, ToJolt(displacement)
  );

  JPH::ShapeCastSettings settings{};
  settings.mExtraConvexRadius = std::max(margin, 0.0f);
  settings.mBackFaceModeConvex = JPH::EBackFaceMode::CollideWithBackFaces;

  JPH::AllHitCollisionCollector<JPH::CastShapeCollector> collector{};
  impl_->system.GetNarrowPhaseQuery().CastShape(
    cast,
    settings,
    cast.mCenterOfMassStart.GetTranslation(),
    collector,
    JPH::BroadPhaseLayerFilter{},
    JPH::ObjectLayerFilter{},
    JPH::IgnoreSingleBodyFilter(ToJolt(id))
  );
  collector.Sort();

  hits.reserve(collector.mHits.size());
  for (auto const& hit : collector.mHits) {
    hits.push_back({ hit.mBodyID2.GetIndexAndSequenceNumber(), hit.mFraction });
  }
  return hits;
}

// ----------------------------------------------------------------------------

ConstraintId PhysicsWorld::createConstraint(ConstraintDesc const& desc) {
  if (!impl_) {
    return kInvalidConstraintId;
  }

  if (desc.body1 == kInvalidBodyId || desc.body2 == kInvalidBodyId || desc.body1 == desc.body2) {
    HLOGW("[physics] a constraint needs two distinct bodies.");
    return kInvalidConstraintId;
  }
  if (lina::length(desc.axis) < 1e-4f) {
    HLOGW("[physics] constraint axis must not be null.");
    return kInvalidConstraintId;
  }

  auto& bodies = impl_->bodies();
  if (!bodies.IsAdded(ToJolt(desc.body1)) || !bodies.IsAdded(ToJolt(desc.body2))) {
    HLOGW("[physics] a constraint needs two existing bodies.");
    return kInvalidConstraintId;
  }

  auto const& locks = impl_->system.GetBodyLockInterfaceNoLock();
  JPH::Body* body1 = locks.TryGetBody(ToJolt(desc.body1));
  JPH::Body* body2 = locks.TryGetBody(ToJolt(desc.body2));
  if (!body1 || !body2) {
    return kInvalidConstraintId;
  }

  JPH::Ref<JPH::TwoBodyConstraint> constraint{BuildConstraint(desc, *body1, *body2)};
  impl_->system.AddConstraint(constraint.GetPtr());

  auto const id = impl_->next_constraint_id++;
  impl_->constraints.emplace(id, Impl::ConstraintEntry{constraint, desc.body1, desc.body2});
  return id;
}

// ----------------------------------------------------------------------------

void PhysicsWorld::destroyConstraint(ConstraintId id) {
  if (!impl_) {
    return;
  }
  auto const it = impl_->constraints.find(id);
  if (it == impl_->constraints.end()) {
    return;
  }
  impl_->system.RemoveConstraint(it->second.constraint.GetPtr());
  impl_->constraints.erase(it);
}

// ----------------------------------------------------------------------------

uint32_t PhysicsWorld::constraint_count() const {
  return impl_ ? static_cast<uint32_t>(impl_->constraints.size()) : 0u;
}

// ----------------------------------------------------------------------------

CollisionGroupId PhysicsWorld::createCollisionGroup(uint32_t member_count) {
  if (!impl_ || member_count == 0u) {
    return kInvalidCollisionGroupId;
  }

  JPH::Ref<JPH::GroupFilterTable> table{new JPH::GroupFilterTable(member_count)};
  for (uint32_t a = 0u; a < member_count; ++a) {
    for (uint32_t b = a + 1u; b < member_count; ++b) {
      table->DisableCollision(a, b);
    }
  }

  auto const id = impl_->next_group_id++;
  impl_->groups.emplace(id, Impl::CollisionGroup{table, member_count});
  return id;
}

// ----------------------------------------------------------------------------

void PhysicsWorld::setGroupCollision(
  CollisionGroupId group, uint32_t member_a, uint32_t member_b, bool enabled
) {
  if (!impl_) {
    return;
  }
  auto const it = impl_->groups.find(group);
  if (it == impl_->groups.end()
   || member_a == member_b
   || member_a >= it->second.member_count
   || member_b >= it->second.member_count) {
    HLOGW("[physics] invalid collision group pair.");
    return;
  }
  if (enabled) {
    it->second.table->EnableCollision(member_a, member_b);
  } else {
    it->second.table->DisableCollision(member_a, member_b);
  }
}

// ----------------------------------------------------------------------------

void PhysicsWorld::destroyCollisionGroup(CollisionGroupId group) {
  if (impl_) {
    impl_->groups.erase(group);
  }
}

// ----------------------------------------------------------------------------

void PhysicsWorld::removeConstraintsOf(BodyId id) {
  for (auto it = impl_->constraints.begin(); it != impl_->constraints.end();) {
    auto const& entry = it->second;
    if (entry.body1 != id && entry.body2 != id) {
      ++it;
      continue;
    }
    impl_->system.RemoveConstraint(entry.constraint.GetPtr());
    it = impl_->constraints.erase(it);
  }
}

} // namespace "physics"

/* -------------------------------------------------------------------------- */