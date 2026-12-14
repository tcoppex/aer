#ifndef AER_ASSETS_PRIVATE_GLTF_LOADER_H_
#define AER_ASSETS_PRIVATE_GLTF_LOADER_H_

#include <vector>
#include <memory>

#include "aer/core/common.h"
#include "aer/assets/asset.h"
#include "aer/assets/load_options.h"
#include "aer/assets/loaders/gltf/cgltf_wrapper.h"

/* -------------------------------------------------------------------------- */

namespace internal::gltf_loader {

void ExtractImages(
  cgltf_data const*,
  std::string_view gltf_path,
  std::vector<assets::ImageData>&
);

void ExtractTextures(
  cgltf_data const*,
  std::vector<assets::Texture>&
);

// Appends the default material last
void ExtractMaterials(
  cgltf_data const*,
  std::vector<assets::ImageData>&,
  std::vector<assets::Texture> const&,
  std::vector<assets::MaterialProxy>&,
  std::vector<assets::MaterialRef>&
);

// Returns mesh_remap
[[nodiscard]]
std::vector<uint32_t> ExtractMeshes(
  cgltf_data const*,
  assets::LoadOptions const&,
  uint32_t default_material,
  std::vector<assets::Mesh>&
);

// One Skeleton per glTF skin (same indices) : joints, hierarchy and bind matrices.
void ExtractSkeletons(
  cgltf_data const*,
  std::vector<assets::Skeleton>&
);

// For each skeleton, bakes the animations driving its joints into uniformly sampled clips.
// Channels which don't target a joint (node animations, morph targets) are ignored.
void ExtractAnimations(
  cgltf_data const*,
  assets::LoadOptions const&,
  std::vector<assets::Skeleton>&
);

// Takes ownership of the skeletons (from ExtractSkeletons / ExtractAnimations).
[[nodiscard]]
std::shared_ptr<assets::Prefab> ExtractPrefab(
  cgltf_data const*,
  assets::LoadOptions const&,
  std::vector<uint32_t> const& mesh_remap,
  std::vector<assets::Skeleton>&& skeletons
);

} // namespace "internal::gltf_loader"

/* -------------------------------------------------------------------------- */

#endif // AER_ASSETS_PRIVATE_GLTF_LOADER_H_