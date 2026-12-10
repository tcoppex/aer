#ifndef AER_ASSETS_LIBRARY_H_
#define AER_ASSETS_LIBRARY_H_

#include <future>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "aer/core/common.h"
#include "aer/core/utils.h"
#include "aer/assets/asset.h"
#include "aer/assets/asset_handle.h"
#include "aer/assets/asset_uploader.h"
#include "aer/assets/load_options.h"

namespace assets {

/* -------------------------------------------------------------------------- */

//
//    Assets Library
//
//  Host-side registry of the assets uploaded to the device.
//
//  Loads glTF files (optionally cached by filename & options), hands them to an
//  AssetUploader and keeps their Prefab, the host data outliving the upload.
//
//  TODO?
//    - Raw AssetHandle with manual release
//    - In-flight requests (Library::request only checks the cache)
//    - release doesn't free device assets (no uploader_->releaseAsset)
//    - Better cache keys than the raw filename string.
//    - Cache cleanup / memory budget
//
class Library {
 public:
  using Ticket = uint32_t;
  static constexpr Ticket kInvalidTicket{kInvalidIndexU32};

  struct Completed {
    Ticket ticket{kInvalidTicket};
    AssetHandle handle{};   //< invalid on failure.
    bool reused{};
  };

 public:
  void init(AssetUploader&);
  void release();

  // --- Synchronous ---

  /* Upload the asset to memory, using the AssetUploader interface. */
  [[nodiscard]]
  AssetHandle upload(Asset&&);

  /* Always loads and uploads a new asset. */
  [[nodiscard]]
  AssetHandle loadUncached(std::string_view filename, LoadOptions = {});

  /* load & upload, shares the asset already loaded (filename, options). */
  [[nodiscard]]
  AssetHandle load(std::string_view filename, LoadOptions = {}, bool *out_reused = nullptr);

  /* Refuses while a pending request targets it.
   * It knows nothing about the scene : use `SceneLoader::releaseAsset` when
   * instances of the asset may be alive. */
  bool releaseAsset(AssetHandle);

  // --- Asynchronous ---

  /* Parses on a worker thread (or reuses the cached asset). */
  [[nodiscard]]
  Ticket request(std::string_view filename, LoadOptions = {});

  /* The request result is discarded, never uploaded nor reported. */
  void cancel(Ticket);

  /* Uploads (at most `max_uploads`) and reports the requests that are done. */
  [[nodiscard]]
  std::vector<Completed> poll(uint32_t max_uploads = 1u);

  [[nodiscard]]
  size_t pending_count() const noexcept {
    return pending_.size();
  }

  [[nodiscard]]
  Prefab const* findPrefab(AssetHandle) const;

 private:
  struct Key {
    std::string filename{};
    LoadOptions options{};
    bool operator==(Key const&) const = default;
  };

  struct KeyHash {
    size_t operator()(Key const& k) const noexcept {
      size_t h = std::hash<std::string>{}(k.filename);
      h = utils::HashCombine(h, k.options.keep_raw_attributes);
      h = utils::HashCombine(h, k.options.keep_indexing_format);
      h = utils::HashCombine(h, k.options.load_animations);
      h = utils::HashCombine(h, k.options.animation_framerate);
      return h;
    }
  };

  struct Entry {
    AssetHandle handle{};
    std::shared_ptr<const Prefab> prefab{};
  };

  struct Pending {
    Ticket ticket{kInvalidTicket};
    Key key{};
    AssetHandle cached{};     //< valid when the asset was already on the device.
    bool cancelled{};
    std::future<std::optional<Asset>> future{};
  };

 private:
  /* Handle of the cached asset for `key`, invalid if none (or released). */
  [[nodiscard]]
  AssetHandle findCached(Key const&);

 private:
  AssetUploader* uploader_{};
  Ticket next_ticket_{};

  std::unordered_map<uint32_t, Entry> entries_{};
  std::unordered_map<Key, AssetHandle, KeyHash> cache_{};
  std::vector<Pending> pending_{};
};

/* -------------------------------------------------------------------------- */

} // namespace "assets"

#endif // AER_ASSETS_LIBRARY_H_