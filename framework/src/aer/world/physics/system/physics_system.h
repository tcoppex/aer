#ifndef AER_WORLD_PHYSICS_SYSTEM_PHYSICS_SYSTEM_H_
#define AER_WORLD_PHYSICS_SYSTEM_PHYSICS_SYSTEM_H_

#include <optional>
#include <vector>

#include "entt/entt.hpp"

#include "aer/core/common.h"
#include "aer/world/physics/simulation.h"

/* -------------------------------------------------------------------------- */

namespace ecs {

class Hierarchy;

//
//    PhysicsSystem
//
//  Simulates the entities having a Collider (and optionally a RigidBody).
//
//  A frame is:
//      update(elapsed_time)    create the missing bodies, step the world,
//                              write the dynamic bodies back into their Transform
//      Hierarchy::update()     compute global transforms
//
class PhysicsSystem {
 public:
  static constexpr float kMaxDeltaTime = 0.1f;

 public:
  PhysicsSystem() = default;
  ~PhysicsSystem();

  // (the registry keeps a pointer to this instance)
  PhysicsSystem(PhysicsSystem const&) = delete;
  PhysicsSystem& operator=(PhysicsSystem const&) = delete;

  bool setup(Hierarchy& scene, physics::SimulationSettings const& settings = {});

  void release();

  void update(float elapsed_time);

  /* While paused bodies are still created, but nothing is simulated. */
  void set_paused(bool paused) noexcept {
    paused_ = paused;
  }

  [[nodiscard]]
  bool paused() const noexcept {
    return paused_;
  }

  [[nodiscard]]
  physics::Simulation& simulation() noexcept {
    return world_;
  }

  [[nodiscard]]
  physics::Simulation const& simulation() const noexcept {
    return world_;
  }

  [[nodiscard]]
  physics::DebugOptions& debug() noexcept {
    return debug_;
  }

  [[nodiscard]]
  physics::Stats const& stats() const noexcept {
    return stats_;
  }

  void set_debug_stats(float milliseconds, uint32_t lines) noexcept {
    stats_.debug_ms = milliseconds;
    stats_.debug_lines = lines;
  }

 private:
  void createPendingBodies();

  void writeBackTransforms();

  void onBodyDestroyed(entt::registry& registry, entt::entity e);

 private:
  Hierarchy* scene_{};
  physics::Simulation world_{};

  std::optional<float> last_elapsed_time_{};
  bool paused_{false};
  physics::DebugOptions debug_{};
  physics::Stats stats_{};

  std::vector<entt::entity> pending_{};
};

} // namespace "ecs"

/* -------------------------------------------------------------------------- */

#endif // AER_WORLD_PHYSICS_SYSTEM_PHYSICS_SYSTEM_H_