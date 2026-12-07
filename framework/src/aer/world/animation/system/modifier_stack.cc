#include "aer/world/animation/system/animation_system.h"
#include "aer/world/animation/system/animation_components.h"
#include "aer/world/animation/system/private/helpers.h"

/* -------------------------------------------------------------------------- */

namespace ecs {

using namespace detail;

// ----------------------------------------------------------------------------

ModifierId AnimationSystem::addModifier(entt::entity instance_root, ModifierFactory const& make) {
  auto* reg = registryFor(instance_root, __FUNCTION__);
  if (!reg) {
    return {};
  }

  ModifierId const id{next_modifier_id_};
  uint32_t added_count = 0u;

  ForEachAnimator(*reg, instance_root, [&](Animator& animator, Skin& skin) {
    auto modifier = make(*reg, skin);
    if (!modifier) {
      return;
    }
    modifier->id = id.index;
    AddModifier(animator, std::move(modifier));
    ++added_count;
  });

  if (added_count == 0u) {
    LOGW("[Animation] no animator of this instance could use the modifier.");
    return {};
  }
  ++next_modifier_id_;
  return id;
}

// ----------------------------------------------------------------------------

bool AnimationSystem::remove(entt::entity instance_root, ModifierId id) {
  auto* reg = registryFor(instance_root, __FUNCTION__);
  if (!reg) {
    return false;
  }

  uint32_t removed_count = 0u;
  ForEachAnimator(*reg, instance_root, [&](Animator& animator, Skin&) {
    auto const count = std::erase_if(animator.modifiers, [&](auto const& modifier) {
      return modifier->id == id.index;
    });
    if (count > 0u) {
      removed_count += static_cast<uint32_t>(count);
      animator.resample = true;
    }
  });
  return removed_count > 0u;
}

// ----------------------------------------------------------------------------

Modifier* AnimationSystem::findModifier(entt::entity instance_root, ModifierId id) const {
  Modifier* found = nullptr;
  auto* reg = registryFor(instance_root);
  if (!reg) {
    return found;
  }
  ForEachAnimator(*reg, instance_root, [&](Animator& animator, Skin&) {
    if (found) {
      return;
    }
    for (auto const& modifier : animator.modifiers) {
      if (modifier->id == id.index) {
        found = modifier.get();
        return;
      }
    }
  });
  return found;
}

// ----------------------------------------------------------------------------

void AnimationSystem::forEachModifier(
  entt::entity instance_root,
  ModifierId id,
  std::function<void(Modifier&)> const& fn
) const {
  auto* reg = registryFor(instance_root);
  if (!reg) {
    return;
  }
  ForEachAnimator(*reg, instance_root, [&](Animator& animator, Skin&) {
    for (auto const& modifier : animator.modifiers) {
      if (modifier->id == id.index) {
        fn(*modifier);
      }
    }
  });
}

// ----------------------------------------------------------------------------

std::optional<LookAt::Aim> AnimationSystem::lookAim(
  entt::entity instance_root,
  ModifierId id
) const {
  std::optional<LookAt::Aim> result{};
  auto* reg = registryFor(instance_root);
  if (!reg) {
    return result;
  }
  ForEachAnimator(*reg, instance_root, [&](Animator& animator, Skin& skin) {
    if (result) {
      return;
    }
    for (auto const& modifier : animator.modifiers) {
      if (auto const* look = As<LookAt>(modifier.get()); look && (look->id == id.index)) {
        result = look->currentAim(*reg, skin);
        return;
      }
    }
  });
  return result;
}

// ----------------------------------------------------------------------------

std::vector<std::string> AnimationSystem::twoBoneIKEndJoints(entt::entity instance_root) const {
  std::vector<std::string> names{};
  auto* reg = registryFor(instance_root);
  if (!reg) {
    return names;
  }
  ForEachAnimator(*reg, instance_root, [&](Animator&, Skin& skin) {
    if (!names.empty() || !skin.skeleton) {
      return;
    }
    auto const& skeleton = *skin.skeleton;
    for (uint32_t j = 0u; j < skeleton.names.size(); ++j) {
      if (ParentOf(skeleton, ParentOf(skeleton, j)) != kInvalidIndexU32) {
        names.push_back(skeleton.names[j]);
      }
    }
  });
  return names;
}

// ----------------------------------------------------------------------------

void AnimationSystem::setCollisionQuery(CollisionQuery query) {
  ground_query_ = std::move(query);
}

} // namespace "ecs"

/* -------------------------------------------------------------------------- */