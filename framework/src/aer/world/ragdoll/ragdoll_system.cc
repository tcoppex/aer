#include "aer/world/ragdoll/ragdoll_system.h"

#include <cmath>
#include <algorithm>
#include <string>
#include <vector>

#include "aer/world/ecs/hierarchy.h"
#include "aer/world/animation/system/animation_system.h"
#include "aer/world/animation/system/animation_components.h"
#include "aer/world/ragdoll/ragdoll_components.h"

/* -------------------------------------------------------------------------- */

namespace ecs {

namespace {

/* First skinned entity of an instance subtree (nested instances are skipped). */
entt::entity FindSkin(entt::registry const& reg, entt::entity root) {
  std::vector<entt::entity> stack{root};
  while (!stack.empty()) {
    auto const e = stack.back();
    stack.pop_back();

    if (reg.all_of<component::Skin>(e)) {
      return e;
    }
    for (auto c = reg.get<component::Node>(e).firstChild; c != entt::null; c = reg.get<component::Node>(c).next) {
      if (!reg.all_of<component::Instance>(c)) {
        stack.push_back(c);
      }
    }
  }
  return entt::null;
}

/* Position of a frame. */
vec3 Translation(mat4 const& m) {
  return m[3].xyz();
}

bool HasUnitScale(mat4 const& m, float tolerance = 0.02f) {
  for (int c = 0; c < 3; ++c) {
    if (std::abs(lina::length(m[c].xyz()) - 1.0f) > tolerance) {
      return false;
    }
  }
  return true;
}

/* assets::Pose of a frame. */
physics::BodyPose PoseOf(mat4 const& frame) {
  physics::BodyPose pose{};
  vec3 scale{};
  lina::decompose_transform_from_matrix(frame, pose.position, pose.rotation, scale);
  return pose;
}

/* Unit direction of a vector given in a frame (unit scale). */
vec3 Direction(mat4 const& frame, vec3 const& local) {
  return lina::normalize(
    local.x * frame[0].xyz() + local.y * frame[1].xyz() + local.z * frame[2].xyz()
  );
}

vec3 ClampLength(vec3 const& v, float max_length) {
  float const l = lina::length(v);
  return (l > max_length) ? (max_length / l) * v : v;
}

/* Angular velocity (world space) taking the rotation `from` to `to` in `dt` seconds. */
vec3 AngularVelocity(quat const& from, quat const& to, float dt) {
  quat q = lina::qmul(to, lina::qconj(from));
  if (q.w < 0.0f) {
    q = -q;   // shortest arc
  }
  vec3 const v{q.x, q.y, q.z};
  float const s = lina::length(v);
  if (s < 1e-6f) {
    return vec3{};
  }
  return (2.0f * std::atan2(s, q.w) / (dt * s)) * v;
}

/* Writes the pose of a body into the local Transform of its joint.
 * The ancestors of the joint must already hold their new pose. */
void WriteJoint(Hierarchy& scene, component::Ragdoll::Bone const& bone, physics::BodyPose const& pose) {
  mat4 const body_world  = lina::transform_matrix(pose.position, pose.rotation, vec3{1.0f, 1.0f, 1.0f});
  mat4 const joint_world = lina::mul(body_world, lina::inverse(bone.offset));

  auto& reg = scene.registry;
  mat4 const parent_world = scene.computeWorldMatrix(reg.get<component::Node>(bone.joint).parent);
  mat4 const local = lina::mul(lina::inverse(parent_world), joint_world);

  auto& transform = reg.get<component::Transform>(bone.joint);
  vec3 scale{};
  lina::decompose_transform_from_matrix(local, transform.translation, transform.rotation, scale);
}

} // namespace

// ----------------------------------------------------------------------------

void RagdollSystem::setup(
  Hierarchy& scene,
  physics::Simulation& simulation,
  AnimationSystem& animation
) {
  scene_ = &scene;
  simulation_ = &simulation;
  animation_ = &animation;
  scene_->registry
    .on_destroy<component::Ragdoll>()
    .connect<&RagdollSystem::onRagdollDestroyed>(this);
}

// ----------------------------------------------------------------------------

void RagdollSystem::release() {
  if (scene_) {
    scene_->registry
      .on_destroy<component::Ragdoll>()
      .disconnect<&RagdollSystem::onRagdollDestroyed>(this);
  }
  scene_ = nullptr;
  simulation_ = nullptr;
  animation_ = nullptr;
  last_elapsed_time_.reset();
}

// ----------------------------------------------------------------------------

bool RagdollSystem::create(entt::entity root, std::span<BoneDesc const> descs) {
  if (!scene_ || !simulation_) {
    return false;
  }
  auto& reg = scene_->registry;

  if (!reg.valid(root) || !reg.all_of<component::Instance>(root)) {
    LOGE("[ragdoll] create: entity is not an instance root.");
    return false;
  }
  if (reg.all_of<component::Ragdoll>(root)) {
    LOGW("[ragdoll] the instance already has a ragdoll.");
    return false;
  }
  if (descs.empty()) {
    return false;
  }

  auto const skin_entity = FindSkin(reg, root);
  if (skin_entity == entt::null) {
    LOGW("[ragdoll] the instance has no skin.");
    return false;
  }
  auto const& skin = reg.get<component::Skin>(skin_entity);
  if (!skin.skeleton) {
    return false;
  }
  auto const& skeleton = *skin.skeleton;
  auto const joint_count = static_cast<uint32_t>(skeleton.jointCount());

  /* Skeleton index of a joint name (invalid if it has no entity). */
  auto const find = [&](std::string_view name) -> uint32_t {
    auto const index = skeleton.findJoint(std::string{name});
    if (index >= joint_count
     || index >= skin.joints.size()
     || skin.joints[index] == entt::null
     || !reg.valid(skin.joints[index])) {
      LOGW("[ragdoll] unknown joint \"{}\".", name);
      return kInvalidIndexU32;
    }
    return index;
  };

  /* True if joint `a` is an ancestor of joint `b`. */
  auto const isAncestor = [&](uint32_t a, uint32_t b) {
    for (auto j = skeleton.parents[b]; j < joint_count; j = skeleton.parents[j]) {
      if (j == a) {
        return true;
      }
    }
    return false;
  };

  // ---- 1. Resolve the bones from the bind pose.

  struct Pending {
    BoneDesc desc{};
    uint32_t joint_index{kInvalidIndexU32};
    uint32_t child_index{kInvalidIndexU32};   // invalid for a leaf
    vec3 end{};                               // far end of the bone, in the joint frame
    float length{0.0f};
    int parent{-1};
  };
  std::vector<Pending> pending{};
  pending.reserve(descs.size());

  for (auto const& desc : descs) {
    Pending p{};
    p.desc = desc;

    p.joint_index = find(desc.joint);
    if (p.joint_index == kInvalidIndexU32) {
      return false;
    }
    if (std::any_of(pending.begin(), pending.end(), [&](Pending const& o) {
      return o.joint_index == p.joint_index;
    })) {
      LOGW("[ragdoll] joint \"{}\" starts two bones.", desc.joint);
      return false;
    }

    mat4 const inv_joint_bind = lina::inverse(skeleton.global_bind_matrices[p.joint_index]);

    if (!desc.child.empty()) {
      p.child_index = find(desc.child);
      if (p.child_index == kInvalidIndexU32) {
        return false;
      }
      if (!isAncestor(p.joint_index, p.child_index)) {
        LOGW("[ragdoll] \"{}\" is not below \"{}\".", desc.child, desc.joint);
        return false;
      }
      p.end = Translation(lina::mul(inv_joint_bind, skeleton.global_bind_matrices[p.child_index]));
    } else {
      vec3 dir = desc.leaf_dir;
      if (lina::length(dir) < 1e-4f) {
        // Continue the direction of the skeleton parent -> joint.
        auto const parent_joint = skeleton.parents[p.joint_index];
        if (parent_joint >= joint_count) {
          LOGW("[ragdoll] the leaf \"{}\" needs a leaf_dir.", desc.joint);
          return false;
        }
        dir = -1.0f * Translation(lina::mul(inv_joint_bind, skeleton.global_bind_matrices[parent_joint]));
      }
      if (lina::length(dir) < 1e-4f) {
        LOGW("[ragdoll] the leaf \"{}\" has no direction.", desc.joint);
        return false;
      }
      p.end = (desc.length / lina::length(dir)) * dir;
    }

    p.length = lina::length(p.end);
    if (p.length < 1e-4f) {
      LOGW("[ragdoll] the bone of joint \"{}\" has no length.", desc.joint);
      return false;
    }
    pending.push_back(p);
  }

  // ---- 2. Parents (independent of the order of the list).

  auto const startingAt = [&](uint32_t joint) -> int {
    for (size_t i = 0; i < pending.size(); ++i) {
      if (pending[i].joint_index == joint) { return static_cast<int>(i); }
    }
    return -1;
  };
  auto const endingAt = [&](uint32_t joint) -> int {
    for (size_t i = 0; i < pending.size(); ++i) {
      if (pending[i].child_index == joint) { return static_cast<int>(i); }
    }
    return -1;
  };

  for (auto& p : pending) {
    if (!p.desc.parent.empty()) {
      auto const parent_joint = find(p.desc.parent);
      if (parent_joint == kInvalidIndexU32) {
        return false;
      }
      if (!isAncestor(parent_joint, p.joint_index)) {
        LOGW("[ragdoll] the parent \"{}\" is not an ancestor of \"{}\".", p.desc.parent, p.desc.joint);
        return false;
      }
      p.parent = startingAt(parent_joint);
      if (p.parent < 0) {
        LOGW("[ragdoll] \"{}\" is not the start of a bone.", p.desc.parent);
        return false;
      }
      continue;
    }

    // The bone ending where this one starts continues it
    p.parent = endingAt(p.joint_index);

    // else the nearest ancestor joint holding a bone (starting there first)
    for (auto a = skeleton.parents[p.joint_index]; p.parent < 0 && a < joint_count; a = skeleton.parents[a]) {
      p.parent = startingAt(a);
      if (p.parent < 0) {
        p.parent = endingAt(a);
      }
    }
  }

  auto const roots = std::count_if(pending.begin(), pending.end(), [](Pending const& p) {
    return p.parent < 0;
  });
  if (roots > 1) {
    for (auto const& p : pending) {
      if (p.parent < 0) {
        LOGW("[ragdoll] the bone \"{}\" has no parent bone.", p.desc.joint);
      }
    }
  }

  // ---- 3. Parents first.

  std::vector<int> order{};
  std::vector<int> rank(pending.size(), -1);   // pending index -> bone index
  order.reserve(pending.size());

  while (order.size() < pending.size()) {
    bool progress = false;
    for (size_t i = 0; i < pending.size(); ++i) {
      if (rank[i] >= 0) {
        continue;
      }
      auto const parent = pending[i].parent;
      if (parent >= 0 && rank[static_cast<size_t>(parent)] < 0) {
        continue;
      }
      rank[i] = static_cast<int>(order.size());
      order.push_back(static_cast<int>(i));
      progress = true;
    }
    if (!progress) {
      LOGW("[ragdoll] the bone parents form a cycle.");
      return false;
    }
  }

  // ---- 4. Bodies.

  auto const group = simulation_->createCollisionGroup(static_cast<uint32_t>(order.size()));
  if (group == physics::kInvalidCollisionGroupId) {
    return false;
  }

  component::Ragdoll ragdoll{};
  ragdoll.group = group;
  ragdoll.bones.reserve(order.size());

  // Undo what was created so far.
  auto const discard = [&]() {
    for (auto const& bone : ragdoll.bones) {
      simulation_->destroyBody(bone.body);
    }
    simulation_->destroyCollisionGroup(group);
    return false;
  };

  for (auto const index : order) {
    auto const& p = pending[static_cast<size_t>(index)];
    entt::entity const joint = skin.joints[p.joint_index];

    mat4 const joint_world = scene_->computeWorldMatrix(joint);
    if (!HasUnitScale(joint_world)) {
      LOGW("[ragdoll] scaled instances are not supported.");
      return discard();
    }

    // Capsule centered on the bone, its +Y axis along it.
    vec3 const dir = (1.0f / p.length) * p.end;
    mat4 const offset = lina::transform_matrix(
      0.5f * p.end,
      lina::shortest_arc(vec3{0.0f, 1.0f, 0.0f}, dir),
      vec3{1.0f, 1.0f, 1.0f}
    );

    physics::BodyDesc body{};
    body.shape     = physics::CapsuleShape{ std::max(0.5f * p.length - p.desc.radius, 0.01f), p.desc.radius };
    body.motion    = physics::MotionType::Kinematic;
    body.density   = p.desc.density;
    body.user_data = static_cast<uint64_t>(entt::to_integral(root));
    body.collision_group  = group;
    body.collision_member = static_cast<uint32_t>(ragdoll.bones.size());

    vec3 scale{};
    lina::decompose_transform_from_matrix(
      lina::mul(joint_world, offset), body.position, body.rotation, scale
    );

    auto const id = simulation_->createBody(body);
    if (id == physics::kInvalidBodyId) {
      LOGW("[ragdoll] body creation failed for joint \"{}\".", p.desc.joint);
      return discard();
    }

    physics::BodyPose const pose{body.position, body.rotation};
    ragdoll.bones.push_back({
      .body       = id,
      .joint      = joint,
      .end        = (p.child_index < joint_count) ? skin.joints[p.child_index]
                                                  : entt::entity{entt::null},
      .offset     = offset,
      .parent     = (p.parent < 0) ? -1 : rank[static_cast<size_t>(p.parent)],
      .joint_type = p.desc.joint_type,
      .bend_axis  = p.desc.bend_axis,
      .target     = pose,
      .previous   = pose,
    });
  }

  LOGD("[ragdoll] {} bones created.", ragdoll.bones.size());
  reg.emplace<component::Ragdoll>(root, std::move(ragdoll));
  return true;
}

// ----------------------------------------------------------------------------

void RagdollSystem::destroy(entt::entity root) {
  if (!scene_ || !scene_->registry.valid(root)) {
    return;
  }
  if (isActive(root) && animation_) {
    animation_->setDriven(root, false);
  }
  // (the destroy callback frees the bodies and their joints)
  scene_->registry.remove<component::Ragdoll>(root);
}

// ----------------------------------------------------------------------------

bool RagdollSystem::activate(entt::entity root) {
  if (!scene_ || !simulation_ || !animation_) {
    return false;
  }
  auto* ragdoll = scene_->registry.try_get<component::Ragdoll>(root);
  if (!ragdoll || ragdoll->active) {
    return false;
  }
  auto& bones = ragdoll->bones;

  // Bodies exactly on their joints, so the joints start at rest.
  std::vector<mat4> joint_worlds(bones.size());
  for (size_t i = 0; i < bones.size(); ++i) {
    joint_worlds[i] = scene_->computeWorldMatrix(bones[i].joint);
    auto const pose = PoseOf(lina::mul(joint_worlds[i], bones[i].offset));
    simulation_->setBodyPose(bones[i].body, pose.position, pose.rotation);
  }

  // Joints between the bones, all or nothing.
  std::vector<physics::ConstraintId> created{};
  for (size_t i = 0; i < bones.size(); ++i) {
    auto const& bone = bones[i];
    if (bone.parent < 0) {
      continue;
    }
    mat4 const& joint_world = joint_worlds[i];
    mat4 const body_world = lina::mul(joint_world, bone.offset);
    vec3 const bone_dir  = Direction(body_world, vec3{0.0f, 1.0f, 0.0f});
    vec3 const bone_side = Direction(body_world, vec3{1.0f, 0.0f, 0.0f});

    physics::ConstraintDesc c{};
    c.body1  = bones[static_cast<size_t>(bone.parent)].body;
    c.body2  = bone.body;
    c.anchor = Translation(joint_world);
    c.joint  = bone.joint_type;
    if (std::holds_alternative<physics::HingeJoint>(bone.joint_type)) {
      c.axis   = Direction(joint_world, bone.bend_axis);
      c.normal = bone_dir;
    } else {
      c.axis   = bone_dir;      // twist axis
      c.normal = bone_side;     // swing plane
    }

    auto const id = simulation_->createConstraint(c);
    if (id == physics::kInvalidConstraintId) {
      LOGW("[ragdoll] joint creation failed.");
      for (auto const created_id : created) {
        simulation_->destroyConstraint(created_id);
      }
      return false;
    }
    created.push_back(id);
  }

  // Dynamic bodies, carrying the motion the animation had.
  for (auto const& bone : bones) {
    simulation_->setMotionType(bone.body, physics::MotionType::Dynamic);

    if (last_dt_ > 1e-5f) {
      vec3 const linear = (1.0f / last_dt_) * (bone.target.position - bone.previous.position);
      vec3 const angular = AngularVelocity(bone.previous.rotation, bone.target.rotation, last_dt_);
      simulation_->setLinearVelocity(bone.body, ClampLength(linear, kMaxInheritedLinearSpeed));
      simulation_->setAngularVelocity(bone.body, ClampLength(angular, kMaxInheritedAngularSpeed));
    }
  }

  animation_->setDriven(root, true);
  ragdoll->active = true;
  return true;
}

// ----------------------------------------------------------------------------

bool RagdollSystem::isActive(entt::entity root) const {
  if (!scene_ || !scene_->registry.valid(root)) {
    return false;
  }
  auto const* ragdoll = scene_->registry.try_get<component::Ragdoll>(root);
  return ragdoll && ragdoll->active;
}

// ----------------------------------------------------------------------------

void RagdollSystem::preStep(float elapsed_time) {
  if (!scene_ || !simulation_) {
    return;
  }

  last_dt_ = last_elapsed_time_
           ? std::clamp(elapsed_time - *last_elapsed_time_, 0.0f, kMaxDeltaTime)
           : 0.0f;
  last_elapsed_time_ = elapsed_time;

  scene_->registry.view<component::Ragdoll>().each([&](component::Ragdoll& ragdoll) {
    if (ragdoll.active) {
      return;
    }
    for (auto& bone : ragdoll.bones) {
      bone.previous = bone.target;
      bone.target = PoseOf(lina::mul(scene_->computeWorldMatrix(bone.joint), bone.offset));
      simulation_->moveKinematic(bone.body, bone.target.position, bone.target.rotation);
    }
  });
}

// ----------------------------------------------------------------------------

void RagdollSystem::postStep() {
  if (!scene_ || !simulation_) {
    return;
  }

  scene_->registry.view<component::Ragdoll>().each([&](component::Ragdoll const& ragdoll) {
    if (!ragdoll.active) {
      return;
    }
    for (auto const& bone : ragdoll.bones) {
      WriteJoint(*scene_, bone, simulation_->bodyPose(bone.body));
    }
  });
}

// ----------------------------------------------------------------------------

void RagdollSystem::onRagdollDestroyed(entt::registry& registry, entt::entity e) {
  auto const& ragdoll = registry.get<component::Ragdoll>(e);
  for (auto const& bone : ragdoll.bones) {
    simulation_->destroyBody(bone.body);
  }
  simulation_->destroyCollisionGroup(ragdoll.group);
}

} // namespace "ecs"

/* -------------------------------------------------------------------------- */