#ifndef AER_WORLD_ASSET_MANAGER_H_
#define AER_WORLD_ASSET_MANAGER_H_

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "aer/core/common.h"
#include "aer/assets/library.h"
#include "aer/world/ecs/hierarchy.h"

/* -------------------------------------------------------------------------- */

class AssetManager {
 public:
  using LoadCallback = std::function<void(entt::entity, bool)>;

 public:
  void init(ecs::Hierarchy&, assets::AssetUploader&);

  void release();

  void update(float time);

  [[nodiscard]]
  AssetHandle addAsset(assets::Asset&&);

  AssetHandle loadAsset(std::string_view, assets::LoadOptions = {});

  bool releaseAsset(AssetHandle);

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

  [[nodiscard]]
  assets::Prefab const* findPrefab(AssetHandle) const;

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
  ecs::Hierarchy* scene_{};
  assets::Library library_{};
  std::vector<PendingLoad> pending_loads_{};
};

/* -------------------------------------------------------------------------- */

#endif // AER_WORLD_ASSET_MANAGER_H_
