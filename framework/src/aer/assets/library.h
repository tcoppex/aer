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
//    Library
//
//  Host-side registry of the assets uploaded to the device.
//
//  Loads glTF files (optionally cached by filename & options), hands them to an
//  AssetUploader and keeps their Prefab, the host data outliving the upload.
//
class Library {
 public:
  using Ticket = uint32_t;
  static constexpr Ticket kInvalidTicket{kInvalidIndexU32};

  struct Loaded {
    AssetHandle handle{};   //< invalid on failure.
    bool reused{};          //< served from the cache (not uploaded by this call).
  };

  struct Completed {
    Ticket ticket{kInvalidTicket};
    AssetHandle handle{};   //< invalid on failure.
    bool reused{};
  };

 public:
  void init(AssetUploader&);
  void release();

  // --- Synchronous ---

  [[nodiscard]]
  AssetHandle add(Asset&&);

  /* Always loads and uploads a new asset. */
  [[nodiscard]]
  AssetHandle load(std::string_view filename, LoadOptions = {});

  /* Like `load`, but shares the asset already loaded for (filename, options). */
  [[nodiscard]]
  Loaded loadCached(std::string_view filename, LoadOptions = {});

  /* Refuses while a pending request targets it. */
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