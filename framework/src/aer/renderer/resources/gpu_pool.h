#ifndef AER_RENDERER_RESOURCES_GPU_POOL_H_
#define AER_RENDERER_RESOURCES_GPU_POOL_H_

#include <string_view>
#include <vector>

#include "aer/core/common.h"
#include "aer/assets/asset_uploader.h"

#include "aer/backend/types.h"  //~ for backend::Image
#include "aer/core/geometry/geometry.h"
#include "aer/assets/types/image_data.h"
#include "aer/renderer/resources/device_asset.h"
#include "aer/renderer/fx/material/material_fx_registry.h"

class RenderContext;

/* -------------------------------------------------------------------------- */

//
//  Manage memory for a scene's device assets (meshes and textures).
//
class GpuPool : public assets::AssetUploader {
 public:
  struct Settings {
    uint64_t vertex_capacity{};
    uint64_t index_capacity{};
    uint32_t max_textures{};

    /* Give the vertex/index buffers the usage flags needed by acceleration
     * structures (fixed at buffer creation).
     * Building the BLAS stays opt-in, see setRayTracingEnabled(). */
    bool ray_tracing{}; //

    // (might migrate elsewhere)
    Geometry::AttributeLocationMap attribute_locations{}; //
  };

 public:
  bool setup(RenderContext const&, MaterialFxRegistry&, Settings const&);
  void release();

  AssetHandle uploadAsset(assets::Asset&&) final;
  bool releaseAsset(AssetHandle) final;

  /* Build (true) or destroy (false) the BLAS of every alive asset, and
   * of the ones uploaded afterwards. Needs Settings::ray_tracing. */
  bool setRayTracingEnabled(bool enabled);

  [[nodiscard]]
  bool ray_tracing_enabled() const noexcept { return ray_tracing_enabled_; }

  // void beginFrame(uint32_t frame_index);     // (retire garbage)
  // void bindTextures();

  /* Construct the image info buffer for the scene textures descriptor set. */
  // std::vector<VkDescriptorImageInfo> buildDescriptorImageInfos() const;

  [[nodiscard]]
  DeviceAsset const* find(AssetHandle) const;

  [[nodiscard]]
  DeviceAsset* find(AssetHandle);

  [[nodiscard]]
  Settings const& settings() const noexcept { return settings_; }

  [[nodiscard]]
  backend::Buffer const& vertex_buffer() const noexcept { return vertex_buffer_; }

  [[nodiscard]]
  backend::Buffer const& index_buffer() const noexcept { return index_buffer_; }

  [[nodiscard]]
  std::vector<backend::Image> const& images() const noexcept { return images_; }

 private:
  bool uploadImages(
    std::span<assets::ImageData const> images,
    std::vector<uint32_t>& out_slots,        // per host image, kInvalidIndexU32 if unusable
    std::vector<uint32_t>& owned_slots       // appended: slots to free on release
  );

  bool uploadGeometry(
    assets::Asset const& asset,
    std::vector<MeshBufferRange> const& rel,
    DeviceAsset const& da
  );

  void writeTextureDescriptor(
    uint32_t texture_slot,
    uint32_t image_slot,
    assets::Sampler const& sampler
  );

  void buildBLAS(DeviceAsset&);

  void freeDeviceResources(DeviceAsset&);

 private:
  RenderContext const* context_ptr_{};
  MaterialFxRegistry * registry_ptr_{};

  Settings settings_{};

  bool ray_tracing_enabled_{};

  VmaVirtualBlock vertex_vblock_{};
  backend::Buffer vertex_buffer_{};

  backend::Buffer index_buffer_{};
  VmaVirtualBlock index_vblock_{};

  std::vector<backend::Image> images_{};
  VmaVirtualBlock texture_vblock_{};

  // (wip)
  std::vector<uint32_t> free_images_{};
  VmaVirtualAllocation default_texture_alloc_{};
  assets::MaterialProxy::TextureBinding default_binding_{};
  uint32_t fallback_image_slot_{}; // white 1x1

  struct Slot {
    DeviceAsset asset{};
    uint32_t generation{};
    bool alive{};
  };
  std::vector<Slot> slots_{};
  std::vector<uint32_t> free_slots_{};

  // [TODO]
  // -----------------------------
  // FreeList images_;
  // FreeList textures_;
  // FrameGarbage garbage_;
  // -----------------------------
};

/* -------------------------------------------------------------------------- */

#endif // AER_RENDERER_RESOURCES_GPU_POOL_H_
