#ifndef AER_ASSETS_ASSET_UPLOADER_H_
#define AER_ASSETS_ASSET_UPLOADER_H_

#include "aer/assets/asset_handle.h"
#include "aer/assets/asset.h"

namespace assets {

/* -------------------------------------------------------------------------- */

class AssetUploader {
 public:
  virtual ~AssetUploader() = default;

  [[nodiscard]]
  virtual AssetHandle uploadAsset(Asset&&) = 0;

  virtual bool releaseAsset(AssetHandle) = 0;
};

/* -------------------------------------------------------------------------- */

} // namespace "assets"

#endif // AER_ASSETS_ASSET_UPLOADER_H_
