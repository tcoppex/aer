#include "aer/assets/asset.h"

#include <iostream>

#include "aer/platform/file_reader.h"
#include "aer/assets/loaders/gltf/gltf_loader.h"
#include "aer/assets/loaders/gltf/decompress.h"

namespace assets {

/* -------------------------------------------------------------------------- */

void InitializeLoaders() {
  stbi_set_flip_vertically_on_load(false); //
}

// ----------------------------------------------------------------------------

std::optional<Asset> LoadGLTF(std::string_view filename, LoadOptions load_options) {
  auto const basename = utils::ExtractBasename(filename);
  auto const ext      = utils::ExtractExtension(filename);

  cgltf_options options{};
  cgltf_result result{};
  cgltf_data* data{};

  FileReader file{};
  if (!file.read(filename)) {
    LOGE("GLTF: failed to read the file.");
    return {};
  }

  result = cgltf_parse(&options, file.buffer.data(), file.buffer.size(), &data);
  if (cgltf_result_success != result) {
    LOGE("GLTF: failed to parse file \"{}\" {}.\n", basename, (int)result);
    return {};
  }

  result = cgltf_load_buffers(&options, data, filename.data());
  if (cgltf_result_success != result) {
    LOGE("GLTF: failed to load buffers in \"{}\" {}.\n", basename, (int)result);
    cgltf_free(data);
    return {};
  }

  Asset A{};

  /* Extract data */
  {
    using namespace internal::gltf_loader;

    // Inflate EXT_meshopt_compression views so the loader only sees regular buffer views.
    if (!DecompressMeshoptBufferViews(data)) {
      LOGE("GLTF: failed to decompress buffer views in \"{}\".\n", basename);
      cgltf_free(data);
      return A;
    }

    // All scenes of the file are described in Asset::prefab (one root list each).
    // Resources are shared by every scene and extracted once.

    // Reserve data.
    A.images.reserve(data->images_count);
    A.textures.reserve(data->textures_count);
    A.materials.reserve(data->materials_count);
    A.material_refs.reserve(data->materials_count);
    A.meshes.reserve(data->meshes_count);
    // A.samplers.reserve(data->samplers_count);

    ExtractImages(data, A.images);
    ExtractTextures(data, A.textures);
    ExtractMaterials(data, A.images, A.textures, A.materials, A.material_refs);

    auto const mesh_remap = ExtractMeshes(
      data,
      load_options,
      static_cast<uint32_t>(A.materials.size() - 1u), // last is default material
      A.meshes
    );

    // Skeletons and the clips driving them live in the prefab, as they are
    // host data shared by every instance.
    std::vector<Skeleton> skeletons{};
    ExtractSkeletons(data, skeletons);
    if (load_options.load_animations) {
      ExtractAnimations(data, load_options, skeletons);
    }

    A.prefab = ExtractPrefab(data, load_options, mesh_remap, std::move(skeletons));
  }

  /* Recalculate the scene global matrices buffer. */
  // updateSceneTreeTransforms();

  /* Wait for the host images to finish loading before using them. */
  for (auto & image : A.images) {
    image.getAsyncResult();
  }
  cgltf_free(data);

#if !defined(NDEBUG)
  size_t clip_count = 0u;
  for (auto const& skeleton : A.prefab->skeletons) {
    clip_count += skeleton.clips.size();
  }

  LOGI("> \"{}.{}\" has been loaded successfully.", basename, ext);
  std::cout << "┌────────────┬───── " << std::endl;
  std::cout << "│ Images     │ " << A.images.size()     << std::endl;
  std::cout << "│ Textures   │ " << A.textures.size()   << std::endl;
  std::cout << "│ Materials  │ " << (A.materials.size()-1) << " + default" << std::endl;
  std::cout << "│ Meshes     │ " << A.meshes.size()     << std::endl;
  std::cout << "│ Skeletons  │ " << A.prefab->skeletons.size() << std::endl;
  std::cout << "│ Clips      │ " << clip_count << std::endl;
  std::cout << "│ Lights     │ " << A.prefab->lights.size() << std::endl;
  std::cout << "│ Nodes      │ " << A.prefab->nodes.size()  << std::endl;
  std::cout << "│ Scenes     │ " << A.prefab->scenes.size() << std::endl;
  std::cerr << "└────────────┴─────" << std::endl;
#endif

  return A;
}

Asset CreateNamedMeshAsset(
  std::string name,
  Mesh mesh,
  std::optional<MaterialProxy> material
) {
  Asset asset{};

  if (material) {
    asset.materials.push_back(std::move(*material));
    asset.material_refs.push_back({
      .model       = MaterialModel::PBRMetallicRoughness, //
      .proxy_index = 0u,
    });
    mesh.primitive_materials_index.assign(mesh.primitive_count(), 0u);
  }
  asset.meshes.push_back(std::move(mesh));

  auto prefab = std::make_shared<Prefab>();
  prefab->nodes.push_back({
    .parent_index = kInvalidIndexU32,
    .mesh_index   = 0u,
    .name         = std::move(name),
  });
  prefab->scenes.push_back({ 0u });
  prefab->default_scene = 0u;

  asset.prefab = std::move(prefab);
  return asset;
}

// ----------------------------------------------------------------------------

Asset CreateMeshAsset(Mesh mesh, std::optional<MaterialProxy> material) {
  return CreateNamedMeshAsset("", mesh, material);
}

/* -------------------------------------------------------------------------- */

#if !defined(NDEBUG)

/* Checks to assert the data structures can be moved / assigned cheaply. */

STATIC_ASSERT_TRIVIALITY(Sampler);
STATIC_ASSERT_TRIVIALITY(Texture);
STATIC_ASSERT_TRIVIALITY(MaterialProxy);
STATIC_ASSERT_TRIVIALITY(MaterialRef);

STATIC_ASSERT_MOVABLE_ONLY(ImageData);

static_assert(std::is_nothrow_move_constructible_v<Mesh>);

// [TODO]
// STATIC_ASSERT_MOVABLE_ONLY(Mesh);
// STATIC_ASSERT_MOVABLE_ONLY(Skeleton);

#endif // NDEBUG

} // namespace "assets"

/* -------------------------------------------------------------------------- */
