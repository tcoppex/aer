#ifndef AER_ECS_ANIMATION_SYSTEM_H_
#define AER_ECS_ANIMATION_SYSTEM_H_

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string_view>
#include <string>
#include <utility>
#include <vector>

#include "entt/entt.hpp"

#include "aer/core/common.h"
#include "aer/animation/graph.h"
#include "aer/animation/pose_cache.h"
#include "aer/animation/ik.h"
#include "aer/ecs/animation/modifiers/look_at.h"
#include "aer/ecs/animation/modifiers/two_bone_ik.h"
#include "aer/ecs/animation/modifiers/foot_ik.h"
#include "aer/ecs/animation/modifiers/chain_ik.h"

/* -------------------------------------------------------------------------- */

namespace ecs {

class Hierarchy;

using namespace animation; //

//
//    AnimationSystem
//
//  Plays skeletal animations of a Hierarchy and builds the skin palettes.
//
//  A frame is:
//      preUpdate(elapsed_time)     animators write their pose into the joints' Transform
//      Hierarchy::update()         compute global transforms
//      postUpdate()                compute skin palettes from the new global transforms
//
class AnimationSystem {
 public:
  static constexpr float kMaxDeltaTime = 0.1f;

 public:
  struct State {
    std::string_view clip{};  // animation or tree name
    std::string_view name{};
    float time{};
    float duration{};
    float speed{1.0f};
    float fade{1.0f};
    bool loop{true};
    bool playing{false};
  };

  /* An animation event crossed during the last `advance`. */
  struct EventDesc {
    entt::entity instance{entt::null};
    std::string_view clip{};
    std::string_view name{};
    float time{};
    float value{};
  };

 public:
  void setup(Hierarchy& scene) {
    scene_ = &scene;
  }

  // --- Frame ---

  void preUpdate(float elapsed_time);

  void postUpdate();

  void advance(float dt);

  // --- Controls ---

  /* Play `clip_name` from its start on every skeleton of the instance having it.
   * Bypass any binded animation state machine.
   * Returns false if none has it. */
  bool play(
    entt::entity instance_root,
    std::string_view clip_name,
    bool loop = true,
    float fade_duration = 0.0f
  );

  /* Freeze, keeping clip, time and the current pose. */
  void pause(entt::entity instance_root);

  /* Continue a paused clip (or restart a finished non looping clip). */
  void resume(entt::entity instance_root);

  /* Discard the clip, rewind and put the joints back to their bind pose. */
  void stop(entt::entity instance_root);

  /* Jump to `time` and resample. */
  void setTime(entt::entity instance_root, float time);

  /* Playback speed multiplier of every animator of the instance. */
  void setSpeed(entt::entity instance_root, float speed);

  /* Loop flag of every animator of the instance (applies to the current clip). */
  void setLoop(entt::entity instance_root, bool loop);

  /* Driven instances keep their clock, state machine and events, but do not write
   * their joints and skip the IK solvers.
   * Releasing them resamples the current pose on the next frame. */
  void setDriven(entt::entity instance_root, bool driven);

  /* Joint names of an instance (skeleton order). */
  [[nodiscard]]
  std::vector<std::string> jointNames(entt::entity instance_root) const;

  /* Names of the clips of an instance. */
  [[nodiscard]]
  std::vector<std::string> clipNames(entt::entity instance_root) const;

  /* Information of the current animation being played. */
  [[nodiscard]]
  State state(entt::entity instance_root) const;

  /* Events fired by the last frame update in playback order.
   * An event shared by several skeletons of an instance is reported once. */
  [[nodiscard]]
  std::span<EventDesc const> events() const noexcept {
    return events_;
  }

  // --- Animation Graph ---

  /* Assign a graph to every animator of the instance and enter its initial state.
   * The description is compiled once per skeleton and shared by every instance given the same
   * pointer. Parameters are reset to their defaults and a the current motion stops.
   * Returns false if no animator could resolve it. */
  bool setGraph(entt::entity instance_root, std::shared_ptr<GraphDesc const> graph);

  /* Play `tree_name` of the graph on every animator having it.
   * Bypass any binded animation state machine.
   * Returns false if none has it. */
  bool playBlendTree(
    entt::entity instance_root,
    std::string_view tree_name,
    float fade_duration = 0.0f
  );

  // --- Parameters ---

  /* Handles are the same for every instance using the same graph. */
  [[nodiscard]]
  ParamId findParameter(entt::entity instance_root, std::string_view name) const;

  bool setParameter(entt::entity instance_root, ParamId id, float value);
  bool setParameter(entt::entity instance_root, std::string_view name, float value);

  [[nodiscard]]
  float parameter(entt::entity instance_root, ParamId id) const;

  [[nodiscard]]
  float parameter(entt::entity instance_root, std::string_view name) const;

  /* Triggers are one-shot parameters.
   * A pending trigger stays so until a transition having it as a condition fires, which consumes it, or until its expiry lapses.
   * `pause` keeps it, `setGraph` clears it.
   * Return false if the instance has no such trigger. */
  bool setTrigger(entt::entity instance_root, ParamId id);
  bool setTrigger(entt::entity instance_root, std::string_view name);

  /* Drop a pending trigger without consuming it. */
  bool resetTrigger(entt::entity instance_root, ParamId id);
  bool resetTrigger(entt::entity instance_root, std::string_view name);

  // --- States ---

  [[nodiscard]]
  StateId findState(entt::entity instance_root, std::string_view name) const;

  /* Force a transition to a state of the machine. */
  bool setState(entt::entity instance_root, StateId state, float fade_duration = 0.0f);
  bool setState(entt::entity instance_root, std::string_view state_name, float fade_duration = 0.0f);

  /* Names of the AnimationStateMachine states of an instance. */
  [[nodiscard]]
  std::vector<std::string> stateNames(entt::entity instance_root) const;

  // --- Modifiers ---

  //  Solved after the hierarchy update. A modifier is added to every animator of the
  //  instance having its joints, under one id; they need an active motion.

  template<typename T>
  [[nodiscard]]
  ModifierId add(entt::entity instance_root, typename T::Desc const& desc) {
    return addModifier(instance_root, [&](entt::registry const& reg, component::Skin const& skin)
      -> std::unique_ptr<Modifier> {
      return T::Create(reg, skin, desc);
    });
  }

  bool remove(entt::entity instance_root, ModifierId id);

  /* The modifier of the first animator that has `id`, nullptr if none or not a T.
   * Valid until the stack changes. */
  template<typename T>
  [[nodiscard]]
  T* get(entt::entity instance_root, ModifierId id) const {
    return As<T>(findModifier(instance_root, id));
  }

  /* Calls fn(T&) in every animator having `id`, returns how many. */
  template<typename T, typename Fn>
  uint32_t forEach(entt::entity instance_root, ModifierId id, Fn&& fn) {
    uint32_t count = 0u;
    forEachModifier(instance_root, id, [&](Modifier& modifier) {
      if (auto* typed = As<T>(&modifier)) {
        fn(*typed);
        ++count;
      }
    });
    return count;
  }

  /* Head position and where its aim axis points (for debug drawing). */
  [[nodiscard]]
  std::optional<LookAt::Aim> lookAim(entt::entity instance_root, ModifierId id) const;

  [[nodiscard]]
  std::vector<std::string> twoBoneIKEndJoints(entt::entity instance_root) const;

  /* Ground height provider shared by every foot rig. */
  void setCollisionQuery(CollisionQuery query);


 private:
  /* Registry of the scene if `instance_root` is an instance root, else nullptr. */
  [[nodiscard]]
  entt::registry* registryFor(entt::entity instance_root, char const* caller = nullptr) const;

  /* Compiled graph for (desc, skeleton), shared through the cache. */
  [[nodiscard]]
  std::shared_ptr<Graph const> acquireGraph(
    std::shared_ptr<GraphDesc const> const& desc,
    Skeleton const& skeleton
  );

  using ModifierFactory = std::function<
    std::unique_ptr<Modifier>(entt::registry const&, component::Skin const&)
  >;

  ModifierId addModifier(entt::entity instance_root, ModifierFactory const& make);

  Modifier* findModifier(entt::entity instance_root, ModifierId id) const;

  void forEachModifier(
    entt::entity instance_root, ModifierId id, std::function<void(Modifier&)> const& fn
  ) const;

 private:
  using GraphKey = std::pair<GraphDesc const*, Skeleton const*>;

  Hierarchy* scene_{};

  PoseCache poses_{};
  std::map<GraphKey, std::weak_ptr<Graph const>> graph_cache_{};
  std::vector<ClipEventHit> hits_{};
  std::vector<EventDesc> events_{};

  std::optional<float> last_elapsed_time_{};
  float last_dt_{0.0f};

  CollisionQuery ground_query_{};
  uint32_t next_modifier_id_{0u};
};

} // namespace "ecs"

/* -------------------------------------------------------------------------- */

#endif // AER_ECS_ANIMATION_SYSTEM_H_
