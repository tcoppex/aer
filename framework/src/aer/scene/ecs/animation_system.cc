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

/* Make `motion` the root of the animator, cross-fading from the pose on screen. */
void StartMotion(
  Animator& animator,
  PoseCache& cache,
  std::unique_ptr<PoseNode> motion,
  float fade_duration
) {
  if ((fade_duration > 0.0f) && !animator.pose.joints.empty()) {
    auto snapshot = cache.acquire(animator.pose.joints.size());
    *snapshot = animator.pose;
    motion = std::make_unique<FadeNode>(
      std::move(motion), std::move(snapshot), fade_duration
    );
  }
  animator.root = std::move(motion);
  animator.playing = true;
  animator.finished = false;
  animator.resample = false;
}

void StartClip(
  Animator& animator,
  PoseCache& cache,
  Skeleton const& skeleton,
  uint32_t clip,
  bool loop,
  float fade_duration
) {
  LOG_CHECK(clip < skeleton.clips.size());
  StartMotion(
    animator,
    cache,
    std::make_unique<ClipNode>(skeleton.clips[clip], loop, animator.speed < 0.0f),
    fade_duration
  );
}

void StartBlendTree(
  Animator& animator,
  PoseCache& cache,
  uint32_t tree,
  float fade_duration
) {
  LOG_CHECK(animator.graph && tree < animator.graph->trees.size());
  StartMotion(
    animator,
    cache,
    std::make_unique<BlendNode1D>(animator.graph->trees[tree], animator.speed < 0.0f),
    fade_duration
  );
}

void EnterState(
  Animator& animator,
  PoseCache& cache,
  Skeleton const& skeleton,
  StateId state,
  float fade_duration
) {
  animator.state = state;

  auto const& resolved = animator.graph->states[state.index];
  if (resolved.tree != kInvalidIndexU32) {
    StartBlendTree(animator, cache, resolved.tree, fade_duration);
  } else {
    StartClip(animator, cache, skeleton, resolved.clip, resolved.loop, fade_duration);
  }
}

[[nodiscard]]
float ReadParameter(Animator const& animator, ParamId id) {
  return (id.valid() && id.index < animator.parameters.size())
       ? animator.parameters[id.index]
       : 0.0f;
}

// ----------------------------

void TickTriggers(Animator& animator, float dt) {
  if (!animator.graph) {
    return;
  }
  auto const& params = animator.graph->parameters;
  for (size_t i = 0; i < params.size() && i < animator.parameters.size(); ++i) {
    if (params[i].trigger
     && (params[i].expiry > 0.0f)
     && (animator.parameters[i] > 0.0f)) {
      animator.parameters[i] = std::max(animator.parameters[i] - dt, 0.0f);
    }
  }
}

/* Returns the number of animators of the instance having `id` as a trigger. */
uint32_t WriteTrigger(
  entt::registry& reg,
  entt::entity instance_root,
  ParamId id,
  bool pending
) {
  if (!IsInstanceRoot(reg, instance_root)) {
    LOGE("[Animation] trigger: entity is not an instance root.");
    return 0u;
  }

  uint32_t count = 0u;
  ForEachAnimator(reg, instance_root, [&](Animator& animator, Skin&) {
    if (!animator.graph
     || !id.valid()
     || (id.index >= animator.parameters.size())) {
      return;
    }
    auto const& param = animator.graph->parameters[id.index];
    if (!param.trigger) {
      return;
    }
    animator.parameters[id.index] = pending
      ? ((param.expiry > 0.0f) ? param.expiry : 1.0f)
      : 0.0f;
    ++count;
  });

  if (count == 0u) {
    LOGW("[Animation] trigger not found in this instance.");
  }
  return count;
}

// ----------------------------

/* Returns the index of the first valid transition, or kInvalidIndexU32. */
[[nodiscard]]
uint32_t FindTransition(Animator const& animator, Skeleton const& skeleton) {
  auto const& transitions = animator.graph->transitions;

  for (uint32_t i = 0u; i < transitions.size(); ++i) {
    auto const& transition = transitions[i];

    bool const any_state = !transition.from.valid();
    if (any_state ? (transition.to == animator.state) : (transition.from != animator.state)) {
      continue;
    }
    if (transition.on_finish && !animator.finished) {
      continue;
    }
    if (transition.exit_time >= 0.0f) {
      auto const nt = animator.root ? animator.root->normalizedTime() : 1.0f;
      if (nt < transition.exit_time) {
        continue;
      }
    }

    bool holds = true;
    for (auto const& condition : transition.conditions) {
      using Op = AnimationStateMachine::Condition::Op;

      float const value = ReadParameter(animator, condition.parameter);
      bool satisfied = false;
      switch (condition.op) {
        case Op::Greater: satisfied = (value > condition.value); break;
        case Op::Less:    satisfied = (value < condition.value); break;
        case Op::Trigger: satisfied = (value > 0.0f);            break;
      }
      holds = holds && satisfied;
    }
    if (holds) {
      return i;
    }
  }
  return kInvalidIndexU32;
}

void UpdateStateMachine(
  Animator& animator,
  PoseCache& cache,
  Skeleton const& skeleton
) {
  if (!animator.graph
   || !animator.state.valid()
   || !(animator.playing || animator.finished)) {
    return;
  }
  auto const i = FindTransition(animator, skeleton);
  if (i == kInvalidIndexU32) {
    return;
  }

  auto const& graph = *animator.graph;
  auto const& transition = graph.transitions[i];

  // when the transition fires it consumes the triggers it was waiting for.
  for (auto const& condition : transition.conditions) {
    if ((condition.op == AnimationStateMachine::Condition::Op::Trigger)
     && (condition.parameter.index < animator.parameters.size())) {
      animator.parameters[condition.parameter.index] = 0.0f;
    }
  }

  LOGD("[Animation] \"{}\": {} -> {}.",
    graph.name,
    graph.states[animator.state.index].name,
    graph.states[transition.to.index].name
  );
  EnterState(animator, cache, skeleton, transition.to, transition.fade);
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
      TickIK(animator, dt);
      TickChain(animator, dt);
      TickLook(animator, dt);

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
        SolveFootIK(*scene_, animator, skin, e, ground_query_, last_dt_);
      }
      SolveLook(*scene_, animator, skin, last_dt_);
      SolveIK(*scene_, animator, skin);
      SolveChainIK(*scene_, animator, skin);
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

// ----------------------------------------------------------------------------
// ----------------------------------------------------------------------------

bool AnimationSystem::setGraph(
  entt::entity instance_root,
  std::shared_ptr<AnimationGraphDesc const> graph
) {
  LOG_CHECK(scene_ != nullptr);
  auto& reg = scene_->registry;

  if (!IsInstanceRoot(reg, instance_root)) {
    LOGE("[Animation] setGraph: entity is not an instance root.");
    return false;
  }
  if (!graph) {
    LOGE("[Animation] setGraph: null graph.");
    return false;
  }

  uint32_t set_count = 0u;
  ForEachAnimator(reg, instance_root, [&](Animator& animator, Skin& skin) {
    if (!skin.skeleton) {
      return;
    }
    auto compiled = acquireGraph(graph, *skin.skeleton);
    if (!compiled) {
      return;
    }

    animator.root.reset();
    animator.finished   = false;
    animator.playing    = false;
    animator.resample   = false;
    animator.graph      = std::move(compiled);
    animator.state      = StateId{};

    animator.parameters.clear();
    for (auto const& param : animator.graph->parameters) {
      animator.parameters.push_back(param.default_value);
    }

    if (animator.graph->initial.valid()) {
      EnterState(animator, poses_, *skin.skeleton, animator.graph->initial, 0.0f);
    }
    ++set_count;
  });
  return set_count > 0u;
}

// ----------------------------------------------------------------------------

bool AnimationSystem::playBlendTree(
  entt::entity instance_root,
  std::string_view tree_name,
  float fade_duration
) {
  LOG_CHECK(scene_ != nullptr);
  auto& reg = scene_->registry;

  if (!IsInstanceRoot(reg, instance_root)) {
    LOGE("[Animation] playBlendTree: entity is not an instance root.");
    return false;
  }

  uint32_t played_count = 0u;
  ForEachAnimator(reg, instance_root, [&](Animator& animator, Skin&) {
    if (!animator.graph) {
      return;
    }
    auto const tree = animator.graph->findTree(tree_name);
    if (tree == kInvalidIndexU32) {
      return;
    }
    StartBlendTree(animator, poses_, tree, fade_duration);
    animator.state = StateId{};
    ++played_count;
  });

  if (played_count == 0u) {
    LOGW("[Animation] no blend tree \"{}\" in this instance.", tree_name);
    return false;
  }
  return true;
}

// ----------------------------------------------------------------------------
// ----------------------------------------------------------------------------

ParamId AnimationSystem::findParameter(entt::entity instance_root, std::string_view name) const {
  LOG_CHECK(scene_ != nullptr);
  auto& reg = scene_->registry;

  ParamId id{};
  if (!IsInstanceRoot(reg, instance_root)) {
    return id;
  }
  ForEachAnimator(reg, instance_root, [&](Animator& animator, Skin&) {
    if (!id.valid() && animator.graph) {
      id = animator.graph->findParameter(name);
    }
  });
  return id;
}

// ----------------------------------------------------------------------------

bool AnimationSystem::setParameter(entt::entity instance_root, ParamId id, float value) {
  LOG_CHECK(scene_ != nullptr);
  auto& reg = scene_->registry;

  if (!IsInstanceRoot(reg, instance_root)) {
    LOGE("[Animation] setParameter: entity is not an instance root.");
    return false;
  }

  uint32_t set_count = 0u;
  ForEachAnimator(reg, instance_root, [&](Animator& animator, Skin&) {
    if (id.valid() && id.index < animator.parameters.size()) {
      animator.parameters[id.index] = value;
      ++set_count;
    }
  });
  return set_count > 0u;
}

// ----------------------------------------------------------------------------

bool AnimationSystem::setParameter(
  entt::entity instance_root,
  std::string_view name,
  float value
) {
  auto const id = findParameter(instance_root, name);
  if (!id.valid()) {
    LOGW("[Animation] no parameter \"{}\" in this instance.", name);
    return false;
  }
  return setParameter(instance_root, id, value);
}

// ----------------------------------------------------------------------------

float AnimationSystem::parameter(entt::entity instance_root, ParamId id) const {
  LOG_CHECK(scene_ != nullptr);
  auto& reg = scene_->registry;

  float value = 0.0f;
  if (!IsInstanceRoot(reg, instance_root)) {
    return value;
  }
  bool found = false;
  ForEachAnimator(reg, instance_root, [&](Animator& animator, Skin&) {
    if (!found) {
      found = true;
      value = ReadParameter(animator, id);
    }
  });
  return value;
}

// ----------------------------------------------------------------------------

float AnimationSystem::parameter(entt::entity instance_root, std::string_view name) const {
  return parameter(instance_root, findParameter(instance_root, name));
}

// ----------------------------------------------------------------------------

bool AnimationSystem::setTrigger(entt::entity instance_root, ParamId id) {
  LOG_CHECK(scene_ != nullptr);
  return WriteTrigger(scene_->registry, instance_root, id, true) > 0u;
}

// ----------------------------------------------------------------------------

bool AnimationSystem::setTrigger(entt::entity instance_root, std::string_view name) {
  return setTrigger(instance_root, findParameter(instance_root, name));
}

// ----------------------------------------------------------------------------

bool AnimationSystem::resetTrigger(entt::entity instance_root, ParamId id) {
  LOG_CHECK(scene_ != nullptr);
  return WriteTrigger(scene_->registry, instance_root, id, false) > 0u;
}

// ----------------------------------------------------------------------------

bool AnimationSystem::resetTrigger(entt::entity instance_root, std::string_view name) {
  return resetTrigger(instance_root, findParameter(instance_root, name));
}

// ----------------------------------------------------------------------------
// ----------------------------------------------------------------------------

StateId AnimationSystem::findState(entt::entity instance_root, std::string_view name) const {
  LOG_CHECK(scene_ != nullptr);
  auto& reg = scene_->registry;

  StateId id{};
  if (!IsInstanceRoot(reg, instance_root)) {
    return id;
  }
  ForEachAnimator(reg, instance_root, [&](Animator& animator, Skin&) {
    if (!id.valid() && animator.graph) {
      id = animator.graph->findState(name);
    }
  });
  return id;
}

// ----------------------------------------------------------------------------

bool AnimationSystem::setState(
  entt::entity instance_root,
  StateId state,
  float fade_duration
) {
  LOG_CHECK(scene_ != nullptr);
  auto& reg = scene_->registry;

  if (!IsInstanceRoot(reg, instance_root)) {
    LOGE("[Animation] setState: entity is not an instance root.");
    return false;
  }

  uint32_t entered_count = 0u;
  ForEachAnimator(reg, instance_root, [&](Animator& animator, Skin& skin) {
    if (!skin.skeleton || !animator.graph || !state.valid()
     || state.index >= animator.graph->states.size()) {
      return;
    }
    EnterState(animator, poses_, *skin.skeleton, state, fade_duration);
    ++entered_count;
  });

  if (entered_count == 0u) {
    LOGW("[Animation] invalid state for this instance.");
    return false;
  }
  return true;
}

// ----------------------------------------------------------------------------

bool AnimationSystem::setState(
  entt::entity instance_root,
  std::string_view state_name,
  float fade_duration
) {
  auto const state = findState(instance_root, state_name);
  if (!state.valid()) {
    LOGW("[Animation] no state \"{}\" in this instance.", state_name);
    return false;
  }
  return setState(instance_root, state, fade_duration);
}

// ----------------------------------------------------------------------------

std::vector<std::string> AnimationSystem::stateNames(entt::entity instance_root) const {
  LOG_CHECK(scene_ != nullptr);
  auto& reg = scene_->registry;

  std::vector<std::string> names{};
  if (!IsInstanceRoot(reg, instance_root)) {
    return names;
  }
  ForEachAnimator(reg, instance_root, [&](Animator& animator, Skin&) {
    if (!names.empty() || !animator.graph) {
      return;
    }
    for (auto const& state : animator.graph->states) {
      names.push_back(state.name);
    }
  });
  return names;
}

// ----------------------------------------------------------------------------

std::shared_ptr<AnimationGraph const> AnimationSystem::acquireGraph(
  std::shared_ptr<AnimationGraphDesc const> const& desc,
  Skeleton const& skeleton
) {
  GraphKey const key{desc.get(), &skeleton};

  if (auto const it = graph_cache_.find(key); it != graph_cache_.end()) {
    if (auto graph = it->second.lock()) {
      return graph;
    }
  }

  auto graph = CompileAnimationGraph(desc, skeleton);
  if (graph) {
    // drop the previous graph when unused
    std::erase_if(graph_cache_, [](auto const& entry) {
      return entry.second.expired();
    });
    // cache the new one.
    graph_cache_[key] = graph;
  }
  return graph;
}

/* -------------------------------------------------------------------------- */

} // namespace "scene"
