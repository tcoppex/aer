#include "aer/world/world.h"
#include "aer/world/effects/dissolve_tween.h"

/* -------------------------------------------------------------------------- */

bool World::setup(physics::SimulationSettings const& settings) {
  LOGD(" > Scene Hierarchy");
  scene_.setup();
  LOGD(" > Animation");
  animation_.setup(scene_);
  LOGD(" > Physics");
  if (!physics_.setup(scene_, settings)) {
    return false;
  }
  LOGD(" > Physics");
  ragdoll_.setup(scene_, physics_.simulation(), animation_);
  return true;
}

// ----------------------------------------------------------------------------

void World::release() {
  ragdoll_.release();
  physics_.release();
}

// ----------------------------------------------------------------------------

void World::update(float t) {
  ecs::UpdateDissolveTweens(scene_, t);
  animation_.preUpdate(t);
  ragdoll_.preStep(t);
  physics_.update(t);
  ragdoll_.postStep();
  scene_.update();
  animation_.postUpdate();
}

// ----------------------------------------------------------------------------

void World::submitDebugDraw(
  vec3 const& camera_position,
  physics::DebugLineFn const& sink
) {
  physics_.simulation().submitDebugDraw(camera_position, physics_.debug(), sink);
}

/* -------------------------------------------------------------------------- */