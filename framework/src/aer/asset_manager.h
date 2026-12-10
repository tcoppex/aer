#ifndef AER_ASSET_MANAGER_H_
#define AER_ASSET_MANAGER_H_

#include <string_view>

#include "aer/core/common.h"
#include "aer/assets/library.h"
#include "aer/world/scene_loader.h"

/* -------------------------------------------------------------------------- */

///
///   AssetManager
///
///     Bridge between assets:Library & World's SceneLoader
///     -> Load Assets & Instantiate them in the world
///
class AssetManager {
 public:
  void init(ecs::Hierarchy&, assets::AssetUploader&);

  void release();

  void update(float time);

  // --- Load Assets + Instanciate ---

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

   * Uses the same cache as load : an asset already on the device is only instantiated.
   */
  entt::entity loadAsync(
    std::string_view,
    entt::entity parent = entt::null,
    mat4 const& local = lina::identity,
    assets::LoadOptions = {},
    SceneLoader::LoadCallback = {}
  );

  /* True while the instance root is waiting for its async load. */
  [[nodiscard]]
  bool isLoading(entt::entity instance_root) const;

  // --- Procedural / reusable assets ---

  [[nodiscard]]
  AssetHandle addAsset(assets::Asset&&);

  bool releaseAsset(AssetHandle);

  entt::entity createInstance(
    AssetHandle,
    entt::entity parent = entt::null,
    mat4 const& local = lina::identity
  );

  void destroyInstance(entt::entity);

  // --- Device-only (no instance) ---

  [[nodiscard]]
  AssetHandle loadAsset(std::string_view, assets::LoadOptions = {});

  [[nodiscard]]
  assets::Prefab const* findPrefab(AssetHandle) const;

  // --- Getters ---

  [[nodiscard]]
  assets::Library& library() noexcept { return library_; }

  [[nodiscard]]
  SceneLoader& loader() noexcept { return loader_; }

 private:
  assets::Library library_{};
  SceneLoader loader_{};
};

/* -------------------------------------------------------------------------- */

#endif // AER_ASSET_MANAGER_H_
