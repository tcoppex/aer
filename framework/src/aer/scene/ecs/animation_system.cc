#include "aer/scene/ecs/animation_system.h"

#include <cmath>
#include <algorithm>
#include <limits>

#include "aer/scene/ecs/hierarchy.h"
#include "aer/scene/ecs/animation_components.h"

#include "aer/scene/ecs/animation/private/helpers.h"

/* -------------------------------------------------------------------------- */

namespace scene {

using namespace detail;

namespace {

using component::Animator;
using component::Skin;

[[nodiscard]]
mat4 PackDualQuat(lina::dualquat const& dq) {
  return mat4{dq.real, dq.dual, vec4{0.0f}, vec4{0.0f}};
}

/* Write a pose into the local Transform of the skin's joints. */
void ApplyPose(entt::registry& reg, Skin const& skin, Pose const& pose) {
  size_t const count = std::min(skin.joints.size(), pose.joints.size());
  for (size_t j = 0; j < count; ++j) {
    auto const joint = skin.joints[j];
    if (joint == entt::null || !reg.valid(joint)) {
      continue;
    }
    if (auto* transform = reg.try_get<component::Transform>(joint)) {
      *transform = pose.joints[j];
    }
  }
}

void DeliverEvents(
  entt::registry const& reg,
  entt::entity animator_entity,
  std::vector<ClipEventHit>& hits,
  std::vector<AnimationSystem::Event>& out
) {
  if (hits.empty()) {
    return;
  }
  auto const instance = FindInstanceRoot(reg, animator_entity);
  size_t const begin = out.size();

  for (auto const& hit : hits) {
    AnimationSystem::Event const event{
      .instance = instance,
      .name     = hit.event->name,
      .clip     = hit.clip->name,
      .time     = hit.event->time,
      .value    = hit.event->value,
    };

    // Same event already reported by another skeleton of the instance.
    bool const duplicate = std::any_of(out.begin(), out.begin() + begin, [&](auto const& o) {
      return (o.instance == event.instance)
          && (o.time == event.time)
          && (o.name == event.name)
          && (o.clip == event.clip);
    });
    if (!duplicate) {
      out.push_back(event);
    }
  }
  hits.clear();
}

} // namespace

/* -------------------------------------------------------------------------- */

void AnimationSystem::preUpdate(float elapsed_time) {
  float const dt = last_elapsed_time_
                 ? std::clamp(elapsed_time - *last_elapsed_time_, 0.0f, kMaxDeltaTime)
                 : 0.0f;
  last_elapsed_time_ = elapsed_time;

  advance(dt);
}

// ----------------------------------------------------------------------------

void AnimationSystem::advance(float dt) {
  LOG_CHECK(scene_ != nullptr);
  auto& reg = scene_->registry;
  last_dt_ = dt;
  events_.clear();

  reg.view<Animator, Skin>().each(
    [&](entt::entity e, Animator& animator, Skin const& skin) {
      if (!skin.skeleton) {
        return;
      }
      auto const& skeleton = *skin.skeleton;

      TickTriggers(animator, dt);
      TickTwoBoneIK(animator, dt);
      TickChainIK(animator, dt);
      TickLookAt(animator, dt);

      UpdateStateMachine(animator, poses_, skeleton);

      // An animator with IK, look-at or chains is resampled every frame, even paused,
      // so the solvers always start from the clean animated pose.
      if (!animator.playing
       && !animator.resample
       && animator.ik.empty()
       && animator.chain.empty()
       && animator.look.empty()) {
        return;
      }
      if (!animator.root) {
        animator.playing = false;
        animator.resample = false;
        return;
      }

      animator.root->evaluate({
        .skeleton   = skeleton,
        .cache      = poses_,
        .parameters = animator.parameters,
        .dt         = dt,
        .delta      = dt * animator.speed,
        .reverse    = animator.speed < 0.0f,
        .playing    = animator.playing,
        .events     = &hits_,
      }, animator.pose);

      DeliverEvents(reg, e, hits_, events_);

      animator.resample = false;
      if (!animator.driven) {
        ApplyPose(reg, skin, animator.pose);
      }

      // Once a cross-fade is over, keep only the motion.
      if (auto child = animator.root->takeChildIfDone()) {
        animator.root = std::move(child);
      }

      if (animator.playing && animator.root->finished()) {
        animator.playing = false;
        animator.finished = true;
        LOGD("[Animation] clip \"{}\" finished.", animator.root->name());
      }
    }
  );
}

// ----------------------------------------------------------------------------

void AnimationSystem::postUpdate() {
  LOG_CHECK(scene_ != nullptr);
  auto& reg = scene_->registry;

  // Solve IK.
  reg.view<Animator, Skin>().each(
    [&](entt::entity e, Animator& animator, Skin const& skin) {
      if (!animator.root
       || animator.driven
       || (animator.ik.empty() && animator.look.empty() && animator.chain.empty())) {
        return;
      }
      if (animator.foot) {
        ApplyFootIK(*scene_, animator, skin, e, ground_query_, last_dt_);
      }
      ApplyLookAt(*scene_, animator, skin, last_dt_);
      ApplyTwoBoneIK(*scene_, animator, skin);
      ApplyChainIK(*scene_, animator, skin);
      if (animator.foot) {
        AlignFeet(*scene_, animator, skin);
      }
    }
  );

  reg.view<Skin, component::GlobalTransform>().each(
    [&](Skin& skin, component::GlobalTransform const& mesh_global) {
      if (!skin.skeleton) {
        return;
      }
      auto const& inverse_binds = skin.skeleton->inverse_bind_matrices;
      size_t const count = std::min({
        skin.joints.size(), skin.matrices.size(), inverse_binds.size()
      });

      // The mesh node is drawn with its own global matrix, so it is cancelled here (glTF).
      mat4 const inverse_mesh = lina::inverse(mesh_global.worldMatrix);

      bool const dqs = (skin.mode == component::Skin::SkinningMode::DualQuaternion);

      for (size_t j = 0; j < count; ++j) {
        auto const joint = skin.joints[j];
        auto const* joint_global = (joint != entt::null && reg.valid(joint))
                                 ? reg.try_get<component::GlobalTransform>(joint)
                                 : nullptr;

        mat4 const m = joint_global
          ? lina::mul(lina::mul(inverse_mesh, joint_global->worldMatrix), inverse_binds[j])
          : mat4{lina::identity};

        skin.matrices[j] = dqs ? PackDualQuat(lina::dual_quat_from_matrix(m)) : m;
      }
      skin.palette_mode = skin.mode;
    }
  );
}

/* -------------------------------------------------------------------------- */

bool AnimationSystem::play(
  entt::entity instance_root,
  std::string_view clip_name,
  bool loop,
  float fade_duration
) {
  LOG_CHECK(scene_ != nullptr);
  auto& reg = scene_->registry;

  if (!IsInstanceRoot(reg, instance_root)) {
    LOGE("[Animation] play: entity is not an instance root.");
    return false;
  }

  uint32_t animator_count = 0u;
  uint32_t played_count = 0u;

  ForEachAnimator(reg, instance_root, [&](Animator& animator, Skin& skin) {
    ++animator_count;
    if (!skin.skeleton) {
      return;
    }
    auto const clip = skin.skeleton->findClip(clip_name);
    if (clip == kInvalidIndexU32) {
      return;
    }

    StartClip(animator, poses_, *skin.skeleton, clip, loop, fade_duration);

    animator.state = StateId{};  // reset to manual control
    ++played_count;
  });

  if (played_count == 0u) {
    LOGW("[Animation] no clip \"{}\" in this instance ({} animator(s)).", clip_name, animator_count);
    return false;
  }
  LOGD("[Animation] play \"{}\" on {}/{} animator(s).", clip_name, played_count, animator_count);
  return true;
}

// ----------------------------------------------------------------------------

void AnimationSystem::pause(entt::entity instance_root) {
  LOG_CHECK(scene_ != nullptr);
  auto& reg = scene_->registry;

  if (!IsInstanceRoot(reg, instance_root)) {
    LOGE("[Animation] pause: entity is not an instance root.");
    return;
  }
  ForEachAnimator(reg, instance_root, [](Animator& animator, Skin&) {
    animator.playing = false;
  });
}

// ----------------------------------------------------------------------------

void AnimationSystem::resume(entt::entity instance_root) {
  LOG_CHECK(scene_ != nullptr);
  auto& reg = scene_->registry;

  if (!IsInstanceRoot(reg, instance_root)) {
    LOGE("[Animation] resume: entity is not an instance root.");
    return;
  }
  ForEachAnimator(reg, instance_root, [](Animator& animator, Skin&) {
    if (!animator.root) {
      return;
    }
    animator.root->onResume(animator.speed < 0.0f);
    animator.finished = false;
    animator.playing = true;
  });
}

// ----------------------------------------------------------------------------

void AnimationSystem::stop(entt::entity instance_root) {
  LOG_CHECK(scene_ != nullptr);
  auto& reg = scene_->registry;

  if (!IsInstanceRoot(reg, instance_root)) {
    LOGE("[Animation] stop: entity is not an instance root.");
    return;
  }
  ForEachAnimator(reg, instance_root, [&](Animator& animator, Skin& skin) {
    animator.root.reset();
    animator.finished = false;
    animator.playing = false;
    animator.resample = false;
    animator.state = StateId{};  // reset to manual control

    // (rest_pose is empty for skeletons without animations as they never moved.)
    if (skin.skeleton && !skin.skeleton->rest_pose.joints.empty()) {
      animator.pose = skin.skeleton->rest_pose;
      if (!animator.driven) {
        ApplyPose(reg, skin, animator.pose);
      }
    }
  });
  LOGD("[Animation] stopped.");
}

// ----------------------------------------------------------------------------

std::vector<std::string> AnimationSystem::jointNames(entt::entity instance_root) const {
  LOG_CHECK(scene_ != nullptr);
  auto& reg = scene_->registry;

  std::vector<std::string> names{};
  if (!IsInstanceRoot(reg, instance_root)) {
    return names;
  }
  ForEachAnimator(reg, instance_root, [&](Animator&, Skin& skin) {
    if (!names.empty() || !skin.skeleton) {
      return;
    }
    names = skin.skeleton->names;
  });
  return names;
}

// ----------------------------------------------------------------------------

std::vector<std::string> AnimationSystem::clipNames(entt::entity instance_root) const {
  LOG_CHECK(scene_ != nullptr);
  auto& reg = scene_->registry;

  std::vector<std::string> names{};
  if (!IsInstanceRoot(reg, instance_root)) {
    return names;
  }
  ForEachAnimator(reg, instance_root, [&](Animator&, Skin& skin) {
    if (!skin.skeleton) {
      return;
    }
    for (auto const& clip : skin.skeleton->clips) {
      if (std::ranges::find(names, clip.name) == names.end()) {
        names.push_back(clip.name);
      }
    }
  });
  return names;
}

// ----------------------------------------------------------------------------

AnimationSystem::State AnimationSystem::state(entt::entity instance_root) const {
  LOG_CHECK(scene_ != nullptr);
  auto& reg = scene_->registry;

  State result{};
  if (!IsInstanceRoot(reg, instance_root)) {
    return result;
  }
  bool found = false;
  ForEachAnimator(reg, instance_root, [&](Animator& animator, Skin&) {
    if (found || !animator.root) {
      return;
    }
    found = true;
    result = {
      .clip     = animator.root->name(),
      .time     = animator.root->time(),
      .duration = animator.root->duration(),
      .speed    = animator.speed,
      .fade     = animator.root->fadeProgress(),
      .loop     = animator.root->looping(),
      .playing  = animator.playing,
    };
    if (animator.graph && animator.state.valid()) {
      result.machine_state = animator.graph->states[animator.state.index].name;
    }
  });
  return result;
}

// ----------------------------------------------------------------------------

void AnimationSystem::setTime(entt::entity instance_root, float time) {
  LOG_CHECK(scene_ != nullptr);
  auto& reg = scene_->registry;

  if (!IsInstanceRoot(reg, instance_root)) {
    LOGE("[Animation] setTime: entity is not an instance root.");
    return;
  }
  ForEachAnimator(reg, instance_root, [time](Animator& animator, Skin&) {
    if (!animator.root) {
      return;
    }
    animator.root->seek(time);
    animator.resample = true;
  });
}

// ----------------------------------------------------------------------------

void AnimationSystem::setSpeed(entt::entity instance_root, float speed) {
  LOG_CHECK(scene_ != nullptr);
  auto& reg = scene_->registry;

  if (!IsInstanceRoot(reg, instance_root)) {
    LOGE("[Animation] setSpeed: entity is not an instance root.");
    return;
  }
  ForEachAnimator(reg, instance_root, [speed](Animator& animator, Skin&) {
    animator.speed = speed;
  });
}

// ----------------------------------------------------------------------------

void AnimationSystem::setLoop(entt::entity instance_root, bool loop) {
  LOG_CHECK(scene_ != nullptr);
  auto& reg = scene_->registry;

  if (!IsInstanceRoot(reg, instance_root)) {
    LOGE("[Animation] setLoop: entity is not an instance root.");
    return;
  }
  ForEachAnimator(reg, instance_root, [loop](Animator& animator, Skin&) {
    if (animator.root) {
      animator.root->setLoop(loop);
    }
  });
}

// ----------------------------------------------------------------------------

void AnimationSystem::setDriven(entt::entity instance_root, bool driven) {
  LOG_CHECK(scene_ != nullptr);
  auto& reg = scene_->registry;

  if (!IsInstanceRoot(reg, instance_root)) {
    LOGE("[Animation] setDriven: entity is not an instance root.");
    return;
  }
  ForEachAnimator(reg, instance_root, [driven](Animator& animator, Skin&) {
    if (animator.driven && !driven) {
      // the animated pose is written back next frame
      animator.resample = true;
    }
    animator.driven = driven;
  });
}

/* -------------------------------------------------------------------------- */

} // namespace "scene"
