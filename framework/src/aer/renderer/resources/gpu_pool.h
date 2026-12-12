#ifndef AER_RENDERER_RESOURCES_GPU_POOL_H_
#define AER_RENDERER_RESOURCES_GPU_POOL_H_

#include <string_view>
#include <vector>

#include "aer/core/common.h"
#include "aer/assets/asset_uploader.h"

#include "aer/gpu/types.h"  //~ for gpu::Image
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

    /* Relocate and defragment the vertex/index buffers into a larger ones when
     * they are full. */
    bool growable{true};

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
  gpu::Buffer const& vertex_buffer() const noexcept { return vertex_.buffer; }

  [[nodiscard]]
  gpu::Buffer const& index_buffer() const noexcept { return index_.buffer; }

  [[nodiscard]]
  std::vector<gpu::Image> const& images() const noexcept { return images_; }

  [[nodiscard]]
  uint32_t generation() const noexcept { return generation_; }

 private:
  enum class HeapKind {
    Vertex,
    Index,
  };

  struct Heap {
    gpu::Buffer         buffer{};
    VmaVirtualBlock     vblock{};
    VkBufferUsageFlags  usage{};
    uint64_t            capacity{};
  };

 private:
  bool allocateRange(HeapKind, uint64_t size, VmaVirtualAllocation*, VkDeviceSize*);

  bool relocate(HeapKind, uint64_t requested);

  bool uploadGeometry(
    assets::Asset const& asset,
    std::vector<MeshBufferRange> const& rel,
    DeviceAsset const& da
  );

  bool uploadImages(
    std::span<assets::ImageData const> images,
    std::vector<uint32_t>& out_slots,        // per host image, kInvalidIndexU32 if unusable
    std::vector<uint32_t>& owned_slots       // appended: slots to free on release
  );

  void writeTextureDescriptor(
    uint32_t texture_slot,
    uint32_t image_slot,
    assets::Sampler const& sampler
  );

  void buildBLAS(DeviceAsset&);

  void freeDeviceResources(DeviceAsset&);

 private:
  RenderContext const*  context_ptr_{};
  MaterialFxRegistry *  registry_ptr_{};

  Settings              settings_{};
  bool                  ray_tracing_enabled_{}; //

  Heap                  vertex_{};
  Heap                  index_{};
  uint32_t              generation_{};          // increment for each realloc

  // --------------

  std::vector<gpu::Image> images_{};
  VmaVirtualBlock texture_vblock_{};

  std::vector<uint32_t> free_images_{};
  VmaVirtualAllocation default_texture_alloc_{};
  assets::MaterialProxy::TextureBinding default_binding_{};
  uint32_t fallback_image_slot_{}; // white 1x1

  // --------------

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
