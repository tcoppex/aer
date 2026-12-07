#include "aer/world/ecs/dissolve.h"

#include <vector>

#include "aer/core/common.h"
#include "aer/world/ecs/scene_components.h"

namespace ecs {

/* -------------------------------------------------------------------------- */

void AddDissolveTween(
  Hierarchy& scene,
  entt::entity e,
  float start_time,
  float duration
) {
  auto& reg = scene.registry;
  reg.get_or_emplace<ecs::component::Dissolve>(e).amount = 1.0f;
  reg.emplace_or_replace<ecs::component::DissolveTween>(
    e,
    ecs::component::DissolveTween{
      .from       = 1.0f,
      .to         = 0.0f,
      .start_time = start_time,
      .duration   = duration,
    }
  );
}

// ----------------------------------------------------------------------------

void UpdateDissolveTweens(
  Hierarchy& scene,
  float time
) {
  auto& reg = scene.registry;
  std::vector<entt::entity> finished{};
  reg.view<component::Dissolve, component::DissolveTween>().each(
    [&](entt::entity e, component::Dissolve& dissolve, component::DissolveTween const& tween) {
      float const t = (tween.duration > 0.0f)
                    ? (time - tween.start_time) / tween.duration
                    : 1.0f;
      float const dt = animation::Ease(tween.easing, t);
      dissolve.amount = tween.from  + dt * (tween.to - tween.from);
      if (t >= 1.0f) {
        finished.push_back(e);
      }
    }
  );
  for (auto const e : finished) {
    reg.remove<component::DissolveTween>(e);
    auto const& dissolve = reg.get<component::Dissolve>(e);
    if (dissolve.amount <= 0.0f) {
      reg.remove<component::Dissolve>(e);
    }
  }
}

/* -------------------------------------------------------------------------- */

} // namespace "scene"