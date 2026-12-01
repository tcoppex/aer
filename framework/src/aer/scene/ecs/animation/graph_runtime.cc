#include "aer/scene/ecs/animation_system.h"

#include <algorithm>
#include <optional>

#include "aer/scene/animation/ik.h"
#include "aer/scene/ecs/hierarchy.h"
#include "aer/scene/ecs/animation_components.h"
#include "aer/scene/ecs/animation/private/helpers.h"

/* -------------------------------------------------------------------------- */

namespace scene {

using namespace detail;

namespace {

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

} // namespace

/* -------------------------------------------------------------------------- */

namespace detail {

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

} // namespace "detail"

/* -------------------------------------------------------------------------- */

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


} // namespace "scene"

/* -------------------------------------------------------------------------- */
