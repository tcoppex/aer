#include "aer/world/scene_loader.h"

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

void SceneLoader::init(Library& library, ecs::Hierarchy& scene) {
  library_ = &library;
  scene_ = &scene;
}

// ----------------------------------------------------------------------------

void SceneLoader::release() {
  /* Nobody will collect these results : let the library drop them. */
  if (library_) {
    for (auto const& job : pending_loads_) {
      library_->cancel(job.ticket);
    }
  }
  pending_loads_.clear();
  library_ = nullptr;
  scene_ = nullptr;
}

// ----------------------------------------------------------------------------

void SceneLoader::update(float time) {
  /* Instantiate the assets finished loading in the background. */
  commitPendingLoads(time);
}

// ----------------------------------------------------------------------------

bool SceneLoader::releaseAsset(AssetHandle ah) {
  LOG_CHECK(scene_);
  LOG_CHECK(library_);

  /* The scene is the source of truth for the live instances. */
  if (ah.valid()) {
    for (auto const [e, inst] : scene_->registry.view<ecs::component::Instance>().each()) {
      if (inst.asset == ah) {
        LOGE("[SceneLoader] releaseAsset: instance(s) still alive.");
        return false;
      }
    }
  }
  return library_->releaseAsset(ah);
}

// ----------------------------------------------------------------------------

entt::entity SceneLoader::createInstance(
  AssetHandle ah,
  entt::entity parent,
  mat4 const& local
) {
  LOG_CHECK(library_);

  if (!ah.valid()) {
    LOGE("[SceneLoader] createInstance: invalid handle");
    return entt::null;
  }

  auto const* prefab = library_->findPrefab(ah);
  if (!prefab) {
    LOGE("[SceneLoader] createInstance: asset {} was not registered through assets::Library.", ah.index);
    return entt::null;
  }
  int const scene_index = -1; // (default scene)
  auto const root = Instantiate(
    *scene_, *prefab, ah, parent, local, scene_index
  );

  return root;
}

// ----------------------------------------------------------------------------

void SceneLoader::destroyInstance(entt::entity instance_root) {
  LOG_CHECK(scene_);
  auto& reg = scene_->registry;
  if (!reg.valid(instance_root)
   || !reg.all_of<ecs::component::Instance>(instance_root)) {
    LOGE("[SceneLoader] destroyInstance: entity is not an instance root.");
    return;
  }

  scene_->destroySubtree(instance_root);
}

// ----------------------------------------------------------------------------

entt::entity SceneLoader::load(
  std::string_view filename,
  entt::entity parent,
  mat4 const& local,
  assets::LoadOptions options
) {
  LOG_CHECK(library_);

  bool reused{};
  auto const ah = library_->load(filename, options, &reused);
  if (!ah.valid()) {
    return entt::null;
  }
  if (auto const e = createInstance(ah, parent, local); e != entt::null) {
    return e;
  }
  if (!reused) {
    // Remove the unused asset from the cache when instantiation failed.
    library_->releaseAsset(ah);
  }
  return entt::null;
}

// ----------------------------------------------------------------------------

entt::entity SceneLoader::loadAsync(
  std::string_view filename,
  entt::entity parent,
  mat4 const& local,
  assets::LoadOptions options,
  LoadCallback on_loaded
) {
  LOG_CHECK(library_);

  auto& scene = *scene_;
  auto& reg = scene.registry;

  if (parent != entt::null && !reg.valid(parent)) {
    LOGE("[SceneLoader] loadAsync: invalid parent entity.");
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
    .ticket    = library_->request(filename, options),
    .on_loaded = std::move(on_loaded),
  });

  return root;
}

// ----------------------------------------------------------------------------

bool SceneLoader::isLoading(entt::entity instance_root) const {
  auto const& reg = scene_->registry;
  return reg.valid(instance_root)
      && reg.all_of<ecs::component::Loading>(instance_root);
}

// ----------------------------------------------------------------------------

void SceneLoader::commitPendingLoads(float time) {
  auto& library = *library_;
  auto& scene = *scene_;
  auto& reg = scene.registry;

  /* Instances destroyed while loading: tell the library to drop their result. */
  std::erase_if(pending_loads_, [&](PendingLoad const& job) {
    if (reg.valid(job.root)) {
      return false;
    }
    library.cancel(job.ticket);
    return true;
  });

  struct Completed {
    entt::entity root;
    LoadCallback on_loaded;
    bool success;
  };
  std::vector<Completed> completed{};

  for (auto const& done : library.poll(kMaxLoadCommitsPerFrame)) {
    auto const it = std::ranges::find(
      pending_loads_, done.ticket, &PendingLoad::ticket
    );
    if (it == pending_loads_.end()) {
      continue;
    }

    PendingLoad job = std::move(*it);
    pending_loads_.erase(it);

    bool success = false;
    auto const* prefab = library.findPrefab(done.handle);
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
      LOGE("[SceneLoader] loadAsync: failed to commit asset {}.", done.handle.index);
      if (!done.reused) {
        library.releaseAsset(done.handle);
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