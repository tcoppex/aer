#ifndef AER_ASSETS_ASSET_H_
#define AER_ASSETS_ASSET_H_

#include <vector>
#include <unordered_map>
#include <memory>
#include <optional>

#include "aer/assets/prefab.h"
#include "aer/assets/load_options.h"
#include "aer/assets/types/image_data.h"
#include "aer/assets/types/texture.h"
#include "aer/assets/types/material.h"
#include "aer/assets/types/material_ref.h"
#include "aer/assets/types/mesh.h"

namespace assets {

/* -------------------------------------------------------------------------- */

struct Asset {
  std::vector<ImageData>      images{};             // (not trivially moveable)
  std::vector<Texture>        textures{};
  std::vector<MaterialProxy>  materials{};
  std::vector<MaterialRef>    material_refs{};
  std::vector<Mesh>           meshes{};

  // outlives geometry bytes (+ skeletons, clips)
  std::shared_ptr<const Prefab> prefab{};
};

// ----------------------------------------------------------------------------

// To call once in the main thread
void InitializeLoaders();

// thread-safe: writes only its own Asset
std::optional<Asset> LoadGLTF(
  std::string_view filename,
  LoadOptions = {}
);

Asset CreateNamedMeshAsset(
  std::string name,
  Mesh mesh,
  std::optional<MaterialProxy> material = std::nullopt
);

Asset CreateMeshAsset(
  Mesh mesh,
  std::optional<MaterialProxy> material = std::nullopt
);

/* -------------------------------------------------------------------------- */

} // namespace "assets"

#endif // AER_ASSETS_ASSET_H_
