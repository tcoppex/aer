#ifndef AER_WORLD_WORLD_H_
#define AER_WORLD_WORLD_H_

#include "aer/core/common.h"

#include "aer/world/ecs/hierarchy.h"
#include "aer/world/animation/system/animation_system.h"
#include "aer/world/physics/system/physics_system.h"
#include "aer/world/ragdoll/ragdoll_system.h"

/* -------------------------------------------------------------------------- */

//
//    World
//
//  Owns the entity registry (Hierarchy) and the systems that step it over time.
//
class World {
 public:
  World() = default;

  ~World() {
    release();
  }

  World(World const&) = delete;
  World& operator=(World const&) = delete;
  World(World&&) = delete;
  World& operator=(World&&) = delete;

  [[nodiscard]]
  bool setup(physics::SimulationSettings const& settings = {});

  void release();

  void update(float elapsed_time);

  /* Submits the physics debug lines to `sink` and records their stats.
   * (the sink maps them to a renderer: World knows nothing about DebugDraw) */
  void submitDebugDraw(vec3 const& camera_position, physics::DebugLineFn const& sink);

  [[nodiscard]]
  ecs::Hierarchy& scene() noexcept { return scene_; }

  [[nodiscard]]
  ecs::Hierarchy const& scene() const noexcept { return scene_; }

  [[nodiscard]]
  ecs::AnimationSystem& animation() noexcept { return animation_; }

  [[nodiscard]]
  ecs::PhysicsSystem& physics() noexcept { return physics_; }

  [[nodiscard]]
  ecs::RagdollSystem& ragdoll() noexcept { return ragdoll_; }

 private:
  ecs::Hierarchy       scene_{};
  ecs::AnimationSystem animation_{};
  ecs::PhysicsSystem   physics_{};
  ecs::RagdollSystem   ragdoll_{};
};

/* -------------------------------------------------------------------------- */

#endif // AER_WORLD_WORLD_H_
