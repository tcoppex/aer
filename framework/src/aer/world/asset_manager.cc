#include "aer/world/asset_manager.h"

#include <algorithm>

#include "aer/world/ecs/instantiate.h"
#include "aer/world/ecs/scene_components.h"
#include "aer/world/effects/dissolve_tween.h"

using namespace assets;

/* -------------------------------------------------------------------------- */

namespace {

/* Max number of async assets uploaded to the device per `update()`. */
constexpr uint32_t kMaxLoadCommitsPerFrame{ 1u };

/* Fade-in duration (seconds) of an async loaded instance, <= 0 to disable. */
constexpr float kAsyncLoadFadeIn{ 0.25f };

} // namespace

/* -------------------------------------------------------------------------- */

void AssetManager::init(ecs::Hierarchy& scene, AssetUploader& uploader) {
  scene_ = &scene;
  library_.init(uploader);
}

// ----------------------------------------------------------------------------

void AssetManager::release() {
  pending_loads_.clear();
  library_.release(); // (waits for the workers)
  scene_ = nullptr;
}

// ----------------------------------------------------------------------------

void AssetManager::update(float time) {
  /* Instantiate the assets finished loading in the background. */
  commitPendingLoads(time);
}

// ----------------------------------------------------------------------------

AssetHandle AssetManager::addAsset(Asset&& asset) {
  return library_.add(std::move(asset));
}

// ----------------------------------------------------------------------------

AssetHandle AssetManager::loadAsset(
  std::string_view filename,
  LoadOptions options
) {
  LOG_CHECK(scene_);
  return library_.load(filename, options);
}

// ----------------------------------------------------------------------------

bool AssetManager::releaseAsset(AssetHandle ah) {
  LOG_CHECK(scene_);

  /* The scene is the source of truth for the live instances. */
  if (ah.valid()) {
    for (auto const [e, inst] : scene_->registry.view<ecs::component::Instance>().each()) {
      if (inst.asset == ah) {
        LOGE("[AssetManager] releaseAsset: instance(s) still alive.");
        return false;
      }
    }
  }
  return library_.releaseAsset(ah);
}

// ----------------------------------------------------------------------------

entt::entity AssetManager::createInstance(
  AssetHandle ah,
  entt::entity parent,
  mat4 const& local
) {
  if (!ah.valid()) {
    LOGE("[AssetManager] createInstance: invalid handle");
    return {};
  }

  auto const* prefab = findPrefab(ah);
  if (!prefab) {
    LOGE("[AssetManager] createInstance: asset {} was not registered through assets::Library.", ah.index);
    return entt::null;
  }
  int const scene_index = -1; // (default scene)
  auto const root = Instantiate(
    *scene_, *prefab, ah, parent, local, scene_index
  );

  return root;
}

// ----------------------------------------------------------------------------

void AssetManager::destroyInstance(entt::entity instance_root) {
  auto& reg = scene_->registry;
  if (!reg.valid(instance_root)
   || !reg.all_of<ecs::component::Instance>(instance_root)) {
    LOGE("[AssetManager] destroyInstance: entity is not an instance root.");
    return;
  }

  scene_->destroySubtree(instance_root);
}

// ----------------------------------------------------------------------------

entt::entity AssetManager::load(
  std::string_view filename,
  entt::entity parent,
  mat4 const& local,
  assets::LoadOptions options
) {
  auto const [ah, reused] = library_.loadCached(filename, options);
  if (!ah.valid()) {
    return entt::null;
  }
  if (auto const e = createInstance(ah, parent, local); e != entt::null) {
    return e;
  }
  if (!reused) {
    library_.releaseAsset(ah);
  }
  return entt::null;
}

// ----------------------------------------------------------------------------

entt::entity AssetManager::loadAsync(
  std::string_view filename,
  entt::entity parent,
  mat4 const& local,
  assets::LoadOptions options,
  LoadCallback on_loaded
) {
  auto& scene = *scene_;
  auto& reg = scene.registry;

  if (parent != entt::null && !reg.valid(parent)) {
    LOGE("[AssetManager] loadAsync: invalid parent entity.");
    return entt::null;
  }

  /* Placeholder: an empty instance root, filled once the asset is committed. */
  auto const root = scene.createStagingEntity<>(parent);
  {
    auto& t = reg.get<ecs::component::Transform>(root);
    lina::decompose_transform_from_matrix(local, t.translation, t.rotation, t.scale);
    reg.emplace<ecs::component::Instance>(root); // (no asset yet)
    reg.emplace<ecs::component::Loading>(root);
  }

  pending_loads_.push_back({
    .root      = root,
    .ticket    = library_.request(filename, options),
    .on_loaded = std::move(on_loaded),
  });

  return root;
}

// ----------------------------------------------------------------------------

bool AssetManager::isLoading(entt::entity instance_root) const {
  auto const& reg = scene_->registry;
  return reg.valid(instance_root)
      && reg.all_of<ecs::component::Loading>(instance_root);
}

// ----------------------------------------------------------------------------

Prefab const* AssetManager::findPrefab(AssetHandle ah) const {
  return library_.findPrefab(ah);
}

// ----------------------------------------------------------------------------

void AssetManager::commitPendingLoads(float time) {
  auto& scene = *scene_;
  auto& reg = scene.registry;

  /* Instances destroyed while loading: tell the library to drop their result. */
  std::erase_if(pending_loads_, [&](PendingLoad const& job) {
    if (reg.valid(job.root)) {
      return false;
    }
    library_.cancel(job.ticket);
    return true;
  });

  struct Completed {
    entt::entity root;
    LoadCallback on_loaded;
    bool success;
  };
  std::vector<Completed> completed{};

  for (auto const& done : library_.poll(kMaxLoadCommitsPerFrame)) {
    auto const it = std::ranges::find(
      pending_loads_, done.ticket, &PendingLoad::ticket
    );
    if (it == pending_loads_.end()) {
      continue;
    }

    PendingLoad job = std::move(*it);
    pending_loads_.erase(it);

    bool success = false;
    auto const* prefab = library_.findPrefab(done.handle);
    if (prefab && InstantiateInto(scene, *prefab, done.handle, job.root)) {
      reg.remove<ecs::component::Loading>(job.root);
      // ------------------
      /* Fade the content in (a Dissolve set on the placeholder is kept). */
      if constexpr (kAsyncLoadFadeIn > 0.0f) {
        ecs::AddDissolveTween(scene, job.root, time, kAsyncLoadFadeIn);
      }
      // ------------------
      success = true;
    } else if (done.handle.valid()) {
      LOGE("[AssetManager] loadAsync: failed to commit asset {}.", done.handle.index);
      if (!done.reused) {
        library_.releaseAsset(done.handle);
      }
    }
    completed.push_back({job.root, std::move(job.on_loaded), success});
  }

  /* Notify once the list is stable: callbacks may start new loads or destroy instances. */
  for (auto& c : completed) {
    if (c.on_loaded) {
      c.on_loaded(c.root, c.success);
    }
    if (!c.success && reg.valid(c.root)) {
      destroyInstance(c.root);
    }
  }
}

/* -------------------------------------------------------------------------- */

