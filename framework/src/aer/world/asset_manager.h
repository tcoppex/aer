#ifndef AER_WORLD_ASSET_MANAGER_H_
#define AER_WORLD_ASSET_MANAGER_H_

#include <functional>
#include <future> //
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "aer/core/common.h"
#include "aer/assets/asset_handle.h"
#include "aer/assets/load_options.h"
#include "aer/assets/asset.h" //

#include "aer/world/ecs/hierarchy.h"

namespace assets {
class AssetUploader;
}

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
  struct Entry {
    AssetHandle handle{};
    std::shared_ptr<const assets::Prefab> prefab{};
  };

  /* Cache key of the assets loaded by `load` / `loadAsync`. */
  struct AssetKey {
    std::string filename{};
    assets::LoadOptions options{};
    bool operator==(AssetKey const&) const = default;
  };

  struct AssetKeyHash {
    size_t operator()(AssetKey const& k) const noexcept {
      size_t h = std::hash<std::string>{}(k.filename);
      h = utils::HashCombine(h, k.options.keep_raw_attributes);
      h = utils::HashCombine(h, k.options.keep_indexing_format);
      h = utils::HashCombine(h, k.options.load_animations);
      h = utils::HashCombine(h, k.options.animation_framerate);
      return h;
    }
  };

  /* Assets being loaded by workers, committed from `update()`. */
  struct PendingLoad {
    entt::entity root{entt::null};
    AssetKey key{};
    LoadCallback on_loaded{};
    AssetHandle cached{};
    std::future<std::optional<assets::Asset>> future{};
  };

 private:
  /* Upload and instantiate the async loads completed by the workers. */
  void commitPendingLoads(float time);

  /* Handle of the cached asset for `key`, invalid if none (or released since). */
  [[nodiscard]]
  AssetHandle findCachedAsset(AssetKey const& key);

  [[nodiscard]]
  AssetHandle adopt(assets::Asset&&);

 private:
  ecs::Hierarchy* scene_{};
  assets::AssetUploader* uploader_{};

  std::unordered_map<uint32_t, Entry> entries_{};

  std::unordered_map<AssetKey, AssetHandle, AssetKeyHash> asset_cache_{};
  std::vector<PendingLoad> pending_loads_{};
};

/* -------------------------------------------------------------------------- */

#endif // AER_WORLD_ASSET_MANAGER_H_
