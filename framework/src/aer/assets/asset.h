#ifndef AER_ASSETS_ASSET_H_
#define AER_ASSETS_ASSET_H_

#include <vector>
#include <unordered_map>
#include <memory>
#include <optional>

#include "aer/assets/prefab.h"
#include "aer/assets/load_options.h"

#include "aer/scene/image_data.h"
#include "aer/scene/texture.h"
#include "aer/scene/material.h"
#include "aer/scene/mesh.h"

namespace assets {

/* -------------------------------------------------------------------------- */

struct Asset {
  std::vector<scene::ImageData>      images{};             // (not trivially moveable)
  std::vector<scene::Texture>        textures{};
  std::vector<scene::MaterialProxy>  materials{};
  std::vector<scene::MaterialRef>    material_refs{};
  std::vector<scene::Mesh>           meshes{};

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
  scene::Mesh mesh,
  std::optional<scene::MaterialProxy> material = std::nullopt
);

Asset CreateMeshAsset(
  scene::Mesh mesh,
  std::optional<scene::MaterialProxy> material = std::nullopt
);

/* -------------------------------------------------------------------------- */

} // namespace "assets"

#endif // AER_ASSETS_ASSET_H_
