#ifndef AER_WORLD_ECS_HIERARCHY_H_
#define AER_WORLD_ECS_HIERARCHY_H_

#include <string_view>
#include <utility>
#include <vector>

#include "entt/entt.hpp"
#include "aer/world/ecs/scene_components.h"

namespace ecs {

/* -------------------------------------------------------------------------- */

class Hierarchy {
 public:
  entt::registry registry{};
  entt::entity root{entt::null};

 public:
  using StagingGroup = decltype(registry.group<
    component::Node,
    component::Transform,
    component::GlobalTransform
  >());

  StagingGroup staging_group() {
   return registry.group<
      component::Node,
      component::Transform,
      component::GlobalTransform
    >();
  }

 public:
  Hierarchy() = default;
  ~Hierarchy() = default;

  void setup();

  void update();

  void updateSubtree(entt::entity e);

  template<typename... Components> [[nodiscard]]
  entt::entity createEntity(entt::entity parent) {
    auto entity = registry.create();

    // All entities requires a hierarchical component.
    registry.emplace<component::Node>(entity);

    // Add additionnal optionnal components.
    (registry.emplace<Components>(entity), ...);

    // Move new entity to its parent.
    moveEntity(entity, parent);

    return entity;
  }

  template<typename... Components> [[nodiscard]]
  entt::entity createStagingEntity(entt::entity parent) {
    return createEntity<
      component::Transform,
      component::GlobalTransform,
      Components...
    >(parent);
  }

  template <typename... Components, typename Func>
  void each(Func&& func) {
    registry.view<Components...>().each(std::forward<Func>(func));
  }

  template <typename... Components, typename Func>
  void each(Func&& func) const {
    registry.view<const Components...>().each(std::forward<Func>(func));
  }

  template<typename... Components> [[nodiscard]]
  decltype(auto) get(entt::entity e) {
    return registry.get<Components...>(e);
  }

  template<typename... Components> [[nodiscard]]
  decltype(auto) get(entt::entity e) const {
    return registry.get<Components...>(e);
  }

  template <typename Component> [[nodiscard]]
  bool hasComponent() const noexcept {
    auto const* pool = registry.storage<Component>();
    return pool != nullptr && !pool->empty();
  }

  template<typename Component> [[nodiscard]]
  Component* findComponent(entt::entity e) {
    for (; e != entt::null; e = get<ecs::component::Node>(e).parent) {
      if (auto* comp = registry.try_get<Component>(e)) {
        return comp;
      }
    }
    return nullptr;
  }

  template<typename Component> [[nodiscard]]
  Component const* findComponent(entt::entity e) const {
    for (; e != entt::null; e = get<ecs::component::Node>(e).parent) {
      if (auto const* comp = registry.try_get<Component>(e)) {
        return comp;
      }
    }
    return nullptr;
  }

  template <typename Component>
  decltype(auto) setComponent(entt::entity e, Component component) {
    return registry.emplace_or_replace<Component>(e, std::move(component));
  }

  template <typename Component>
  bool removeComponent(entt::entity e) {
    return registry.remove<Component>(e) > 0;
  }

  /* Move an entity to a new parent or the root when newParent is null. */
  void moveEntity(entt::entity e, entt::entity newParent);

  /* Entities of the subtree, `root` first (parents before children). */
  [[nodiscard]]
  std::vector<entt::entity> collectSubtree(entt::entity subtree_root) const;

  /* Detach `subtree_root` from its parent and destroy it and all descendants.
   * The hierarchy root cannot be destroyed. */
  void destroySubtree(entt::entity subtree_root);

  /* Resolve "A/B/C" by walking children from `from` (default: hierarchy root),
   * comparing each Name to one path segment. Returns entt::null if not found. */
  [[nodiscard]]
  entt::entity find(std::string_view path, entt::entity from = entt::null) const;

  /* World matrix composed from the local Transforms, walking up the parents.
   * Unlike GlobalTransform it is valid before `update()` (new entities, joints
   * written earlier in the frame). */
  [[nodiscard]]
  mat4 computeWorldMatrix(entt::entity e) const;

 private:
  void updateGlobalTransform(StagingGroup &group, entt::entity e, mat4 const& parent_matrix);
};

/* -------------------------------------------------------------------------- */

} // namespace "scene"

#endif // AER_WORLD_ECS_HIERARCHY_H_