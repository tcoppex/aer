#ifndef AER_SCENE_ASSET_H_
#define AER_SCENE_ASSET_H_

#include <vector>
#include <unordered_map>
#include <memory>
#include <optional>

#include "aer/core/transform.h"
#include "aer/scene/load_options.h"
#include "aer/scene/image_data.h"
#include "aer/scene/texture.h"
#include "aer/scene/material.h"
#include "aer/scene/mesh.h"
#include "aer/animation/skeleton.h"
// #include "aer/scene/sampler.h"

/* -------------------------------------------------------------------------- */

namespace scene {

struct PrefabNode {
  uint32_t parent_index{kInvalidIndexU32};
  uint32_t mesh_index{kInvalidIndexU32};
  uint32_t skin_index{kInvalidIndexU32};            // in Prefab::skeletons
  uint32_t source_node{kInvalidIndexU32};           // glTF node index (appears once per scene using it)

  Transform transform{};
  std::string name{};

  // (use component::MorphTarget directly?)
  std::vector<float> morph_weights{};               // default morph target weights (empty = none)
};

// ----------------------------------------------------------------------------

struct Prefab {
  std::vector<PrefabNode> nodes{};
  std::vector<std::vector<uint32_t>> scenes{};      // root node ids per glTF scene
  uint32_t default_scene{0u};

  // One per glTF skin with the clips driving them.
  // (host only, immutable and shared by every instance of the asset)
  std::vector<animation::Skeleton> skeletons{};
};

// ----------------------------------------------------------------------------

struct Asset {
  std::vector<ImageData>      images{};             // (not trivially moveable)
  std::vector<Texture>        textures{};
  std::vector<MaterialProxy>  materials{};
  std::vector<MaterialRef>    material_refs{};
  std::vector<Mesh>           meshes{};
  // std::vector<Sampler>        samplers{};

  std::shared_ptr<const Prefab> prefab{};           // outlives geometry bytes (+ skeletons, clips)
};

// ----------------------------------------------------------------------------

// To call once in the main thread
void IntializeAssetLoaders();

// thread-safe: writes only its own Asset
std::optional<Asset> LoadGLTF(std::string_view filename, LoadOptions = {});

Asset CreateNamedMeshAsset(
  std::string name,
  Mesh mesh,
  std::optional<MaterialProxy> material = std::nullopt
);

Asset CreateMeshAsset(Mesh mesh, std::optional<MaterialProxy> material = std::nullopt);

} // namespace "scene"

/* -------------------------------------------------------------------------- */

#endif // AER_SCENE_ASSET_H_
