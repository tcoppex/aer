#include <unordered_map>
#include <vector>

#include "aer/world/ecs/instantiate.h"

#include "aer/core/common.h"
#include "aer/world/ecs/animation/animation_system.h"
#include "aer/world/ecs/scene_components.h"
#include "aer/world/ecs/animation/animation_components.h"
#include "aer/assets/prefab.h"

namespace ecs {

/* -------------------------------------------------------------------------- */

//
// Creates an instance root entity then creates the prefab’s nodes under it with their own TRS.
// The root is used to move, reparent or destroy it.
// If a glTF scene has several root nodes, the instance root is also what groups them.
//

entt::entity Instantiate(
  Hierarchy& scene,
  assets::Prefab const& prefab,
  AssetHandle asset_handle,
  entt::entity parent,
  mat4 const& local,
  int scene_index
) {
  auto& reg = scene.registry;

  if (parent != entt::null && !reg.valid(parent)) {
    LOGE("Instantiate: invalid parent entity.");
    return entt::null;
  }

  /* Instance root: the handle to move, reparent or destroy. */
  auto const instance_root = scene.createStagingEntity<>(parent);
  {
    auto& t = reg.get<component::Transform>(instance_root);
    lina::decompose_transform_from_matrix(local, t.translation, t.rotation, t.scale);
  }

  if (!InstantiateInto(scene, prefab, asset_handle, instance_root, scene_index)) {
    scene.destroySubtree(instance_root);
    return entt::null;
  }
  return instance_root;
}

// ----------------------------------------------------------------------------

bool InstantiateInto(
  Hierarchy& scene,
  assets::Prefab const& prefab,
  AssetHandle asset_handle,
  entt::entity instance_root,
  int scene_index
) {
  auto& reg = scene.registry;

  if (!reg.valid(instance_root)) {
    LOGE("InstantiateInto: invalid instance root.");
    return false;
  }
  if (prefab.scenes.empty()) {
    LOGE("Instantiate: prefab has no scene.");
    return false;
  }

  uint32_t const s = (scene_index < 0) ? prefab.default_scene
                                       : static_cast<uint32_t>(scene_index);
  if (s >= prefab.scenes.size()) {
    LOGE("Instantiate: scene index {} out of range ({} scenes).", s, prefab.scenes.size());
    return false;
  }

  /* The Instance component is what makes the entity an instance root. */
  reg.emplace_or_replace<component::Instance>(
    instance_root,
    component::Instance{asset_handle}
  );

  std::vector<char> is_root(prefab.nodes.size(), 0);
  for (uint32_t r : prefab.scenes[s]) {
    is_root[r] = 1;
  }

  std::vector<entt::entity> created(prefab.nodes.size(), entt::entity{entt::null});
  for (uint32_t i = 0; i < prefab.nodes.size(); ++i) {
    auto const& node = prefab.nodes[i];

    entt::entity parent_entity;
    if (node.parent_index == kInvalidIndexU32) {
      if (!is_root[i]) {
        continue;
      }
      parent_entity = instance_root;
    } else {
      parent_entity = created[node.parent_index];
      if (parent_entity == entt::null) {
        continue;
      }
    }

    auto const e = scene.createStagingEntity<>(parent_entity);
    created[i] = e;

    reg.get<component::Transform>(e) = node.transform;
    if (!node.name.empty()) {
      reg.emplace<component::Name>(e, component::Name{node.name});
    }
    if (node.mesh_index != kInvalidIndexU32) {
      reg.emplace<component::Renderable>(e, component::Renderable{asset_handle, node.mesh_index});
      if (!node.morph_weights.empty()) {
        reg.emplace<component::MorphWeights>(e, component::MorphWeights{node.morph_weights});
      }
    }
  }

  /* Skins and animators, once every node entity exists so joints can be resolved. */
  {
    // glTF node index -> entity (local to this instance, so instances never share joints).
    std::unordered_map<uint32_t, entt::entity> node_entity{};
    node_entity.reserve(prefab.nodes.size());
    for (uint32_t i = 0; i < prefab.nodes.size(); ++i) {
      if (created[i] != entt::null && prefab.nodes[i].source_node != kInvalidIndexU32) {
        node_entity.try_emplace(prefab.nodes[i].source_node, created[i]);
      }
    }

    std::vector<char> has_animator(prefab.skeletons.size(), 0);

    for (uint32_t i = 0; i < prefab.nodes.size(); ++i) {
      auto const& node = prefab.nodes[i];
      auto const e = created[i];
      if (e == entt::null || node.skin_index == kInvalidIndexU32) {
        continue;
      }
      if (node.skin_index >= prefab.skeletons.size()) {
        LOGW("Instantiate: skin index {} out of range ({} skeletons).",
             node.skin_index, prefab.skeletons.size());
        continue;
      }

      auto const& skeleton = prefab.skeletons[node.skin_index];
      auto const joint_count = skeleton.jointCount();

      auto& skin = reg.emplace<component::Skin>(e);
      skin.skeleton_index = node.skin_index;
      skin.skeleton = &skeleton;
      skin.joints.assign(joint_count, entt::entity{entt::null});
      skin.matrices.assign(joint_count, mat4{lina::identity});

      for (size_t j = 0; j < joint_count; ++j) {
        if (auto const it = node_entity.find(skeleton.joint_nodes[j]); it != node_entity.end()) {
          skin.joints[j] = it->second;
        }
      }

      // One animator per skeleton, even when several mesh nodes share the skin.
      if (!has_animator[node.skin_index]) {
        has_animator[node.skin_index] = 1;
        reg.emplace<component::Animator>(e); // (uses the Skin of the same node)
      }
    }
  }

  return true;
}

// ----------------------------------------------------------------------------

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