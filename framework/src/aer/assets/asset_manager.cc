#include "aer/assets/asset_manager.h"

#include <chrono>

#include "aer/assets/asset_uploader.h"
#include "aer/assets/instantiate.h"
#include "aer/world/ecs/scene_components.h"
#include "aer/world/effects/dissolve_tween.h"

namespace assets {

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
  uploader_ = &uploader;
}

// ----------------------------------------------------------------------------

void AssetManager::release() {
  for (auto& job : pending_loads_) {
    if (job.future.valid()) {
      job.future.wait();
    }
  }
  pending_loads_.clear();
  asset_cache_.clear();
  entries_.clear();

  scene_ = nullptr;
  uploader_ = nullptr;
}

// ----------------------------------------------------------------------------

void AssetManager::update(float time) {
  /* Instantiate the assets finished loading in the background. */
  commitPendingLoads(time);
}

// ----------------------------------------------------------------------------

AssetHandle AssetManager::addAsset(Asset&& asset) {
  return adopt(std::move(asset));
}

// ----------------------------------------------------------------------------

AssetHandle AssetManager::loadAsset(
  std::string_view filename,
  LoadOptions options
) {
  LOG_CHECK(scene_ && uploader_);

  if (auto asset = LoadGLTF(filename, options); asset) {
    return adopt(std::move(*asset));
  }
  LOGE("[AssetManager] failed to load asset \"{}\"", filename);
  return {};
}

// ----------------------------------------------------------------------------

bool AssetManager::releaseAsset(AssetHandle ah) {
  LOG_CHECK(scene_ && uploader_);

  if (!ah.valid()) {
    LOGE("[AssetManager] releaseAsset: invalid handle");
    return false;
  }

  auto const it = entries_.find(ah.index);
  if (it == entries_.end() || it->second.handle != ah) {
    LOGW("[AssetManager] releaseAsset: stale handle");
    return false;
  }

  /* An async load might still target it. */
  for (auto const& job : pending_loads_) {
    if (job.cached == ah) {
      LOGE("[AssetManager] releaseAsset: a pending load uses this asset.");
      return false;
    }
  }

  /* The scene is the source of truth for the live instances. */
  auto& reg = scene_->registry;
  for (auto const [e, inst] : reg.view<ecs::component::Instance>().each()) {
    if (inst.asset == ah) {
      LOGE("[AssetManager] releaseAsset: instance(s) still alive.");
      return false;
    }
  }

  if (!uploader_->releaseAsset(ah)) {
    return false;
  }

  std::erase_if(asset_cache_, [ah](auto const& entry) {
    return entry.second == ah;
  });
  entries_.erase(it);
  return true;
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
    LOGE("[AssetManager] createInstance: asset {} was not registered through AssetManager (use addAsset/loadAsset)", ah.index);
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
  AssetKey key{std::string(filename), options};

  auto ah = findCachedAsset(key);
  bool const from_cache = ah.valid();
  if (!from_cache) {
    ah = loadAsset(filename, options);
  }
  if (!ah.valid()) {
    return entt::null;
  }

  if (auto const e = createInstance(ah, parent, local); e != entt::null) {
    if (!from_cache) {
      asset_cache_[std::move(key)] = ah;
    }
    return e;
  }
  if (!from_cache) {
    releaseAsset(ah);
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

  PendingLoad job{
    .root      = root,
    .key       = {std::string(filename), options},
    .on_loaded = std::move(on_loaded),
  };

  if (auto const ah = findCachedAsset(job.key); ah.valid()) {
    job.cached = ah;
  } else {
    job.future = utils::RunTaskGeneric<std::optional<Asset>>(
      [file = job.key.filename, options] {
        return LoadGLTF(file, options);
      }
    );
  }

  pending_loads_.push_back(std::move(job));
  return root;
}

// ----------------------------------------------------------------------------

bool AssetManager::isLoading(entt::entity instance_root) const {
  auto const& reg = scene_->registry;
  return reg.valid(instance_root)
      && reg.all_of<ecs::component::Loading>(instance_root);
}

/* -------------------------------------------------------------------------- */

AssetHandle AssetManager::adopt(Asset&& asset) {
  /* Keep the prefab before the asset is consumed by the uploader. */
  auto prefab = asset.prefab;

  auto const ah = uploader_->uploadAsset(std::move(asset));
  if (ah.valid()) {
    entries_[ah.index] = Entry{ah, std::move(prefab)};
  }
  return ah;
}

// ----------------------------------------------------------------------------

Prefab const* AssetManager::findPrefab(AssetHandle ah) const {
  auto const it = entries_.find(ah.index);
  return (it != entries_.end() && it->second.handle == ah)
       ? it->second.prefab.get()
       : nullptr;
}

// ----------------------------------------------------------------------------

AssetHandle AssetManager::findCachedAsset(AssetKey const& key) {
  auto const it = asset_cache_.find(key);
  if (it == asset_cache_.end()) {
    return {};
  }
  if (findPrefab(it->second)) {
    return it->second;
  }
  asset_cache_.erase(it);
  return {};
}

// ----------------------------------------------------------------------------

void AssetManager::commitPendingLoads(float time) {
  auto& scene = *scene_;
  auto& reg = scene.registry;

  struct Completed {
    entt::entity root;
    LoadCallback on_loaded;
    bool success;
  };
  std::vector<Completed> completed{};
  uint32_t uploads = 0u;

  for (auto it = pending_loads_.begin();
       it != pending_loads_.end() && uploads < kMaxLoadCommitsPerFrame;
  ) {
    bool const ready = it->cached.valid()
                    || it->future.wait_for(std::chrono::seconds::zero()) == std::future_status::ready;
    if (!ready) {
      ++it;
      continue;
    }

    /* Take the job out of the list before touching the scene. */
    PendingLoad job = std::move(*it);
    it = pending_loads_.erase(it);

    std::optional<Asset> asset{};
    if (job.future.valid()) {
      asset = job.future.get();
    }

    /* The instance was destroyed while loading: drop the host data, no notification. */
    if (!reg.valid(job.root)) {
      continue;
    }

    auto ah = job.cached;
    bool uploaded = false;
    if (!ah.valid()) {
      ah = findCachedAsset(job.key);
    }
    if (!ah.valid()) {
      if (asset) {
        ++uploads;
        ah = adopt(std::move(*asset));
        uploaded = ah.valid();
        if (uploaded) {
          asset_cache_[job.key] = ah;
        }
      } else {
        LOGE("[AssetManager] loadAsync: failed to load \"{}\".", job.key.filename);
      }
    }

    bool success = false;
    if (auto const* prefab = findPrefab(ah);
        prefab && InstantiateInto(scene, *prefab, ah, job.root)) {
      reg.remove<ecs::component::Loading>(job.root);

      /* Fade the content in (a Dissolve set on the placeholder is kept). */
      if constexpr (kAsyncLoadFadeIn > 0.0f) {
        ecs::AddDissolveTween(scene, job.root, time, kAsyncLoadFadeIn);
      }
      success = true;
    } else if (ah.valid()) {
      LOGE("[AssetManager] loadAsync: failed to commit \"{}\".", job.key.filename);
      if (uploaded) {
        releaseAsset(ah);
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

} // namespace "assets"
