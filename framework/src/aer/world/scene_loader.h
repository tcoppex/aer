#ifndef AER_WORLD_SCENE_LOADER_H_
#define AER_WORLD_SCENE_LOADER_H_

#include <functional>
#include <string_view>
#include <vector>

#include "aer/core/common.h"
#include "aer/assets/library.h"
#include "aer/world/ecs/hierarchy.h"

/* -------------------------------------------------------------------------- */

//
//    SceneLoader
//
//  World side of the asset pipeline : instantiates the assets of an
//  `assets::Library` into the scene hierarchy, and orchestrates async loads
//  (placeholder entity, per-frame commit, fade-in, callbacks).
//
//  It never owns the library : it must outlive the loader.
//
class SceneLoader {
 public:
  using LoadCallback = std::function<void(entt::entity, bool)>;

 public:
  void init(assets::Library&, ecs::Hierarchy&);

  void release();

  void update(float time);

  // --- Library forwarding ---

  /* Release an asset of the library.
   * Refuses while an instance of it is alive in the scene. */
  bool releaseAsset(AssetHandle);

  // --- Instances ---

  entt::entity createInstance(
    AssetHandle,
    entt::entity parent = entt::null,
    mat4 const& local = lina::identity
  );

  void destroyInstance(entt::entity);

  /* Load a glTF file and instantiate it.
   * The asset is cached by (filename, options) : loading the same file again
   * instantiates the asset already on the device.
   * It stays alive until `releaseAsset` (once no instance remains) or shutdown. */
  entt::entity load(
    std::string_view,
    entt::entity parent = entt::null,
    mat4 const& local = lina::identity,
    assets::LoadOptions = {}
  );

  /* Asynchronous version of `load`.
   *
   * Returns right away an empty instance root the caller can move,
   * parent to or destroy. The file is parsed on a worker thread, then its
   * content is uploaded and instantiated under that root from `update()`.
   *
   * `on_loaded` is called once when done, success or not. It is not called if
   * the root is destroyed before the load completes.
   *
   * Uses the same cache as load : an asset already on the device is only instantiated.
   */
  entt::entity loadAsync(
    std::string_view,
    entt::entity parent = entt::null,
    mat4 const& local = lina::identity,
    assets::LoadOptions = {},
    LoadCallback = {}
  );

  /* True while the instance root is waiting for its async load. */
  [[nodiscard]]
  bool isLoading(entt::entity instance_root) const;

  /* Number of async loads not committed yet. */
  [[nodiscard]]
  size_t pending_load_count() const noexcept {
    return pending_loads_.size();
  }

 private:
  /* An async load, waiting for the library to hand its asset over. */
  struct PendingLoad {
    entt::entity root{entt::null};
    assets::Library::Ticket ticket{assets::Library::kInvalidTicket};
    LoadCallback on_loaded{};
  };

 private:
  /* Instantiate the async loads completed by the library. */
  void commitPendingLoads(float time);

 private:
  assets::Library* library_{};
  ecs::Hierarchy* scene_{};
  std::vector<PendingLoad> pending_loads_{};
};

/* -------------------------------------------------------------------------- */

#endif // AER_WORLD_SCENE_LOADER_H_