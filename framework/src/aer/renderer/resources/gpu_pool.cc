#include "aer/renderer/resources/gpu_pool.h"

#include <algorithm>

#include "aer/core/utils.h"
#include "aer/assets/asset.h"
#include "aer/renderer/resources/mesh_utils.h"
#include "aer/renderer/render_context.h"
#include "aer/renderer/rt/blas_builder.h"
#include "aer/renderer/fx/material/material_fx.h"

#include "aer/shaders/vertex_layout.h"

/* -------------------------------------------------------------------------- */

namespace {

constexpr uint64_t kVertexAlignment = 16u; //
constexpr uint64_t kIndexAlignment  = 4u; //

/* Max size of the staging buffer used to upload geometry (copied by chunks). */
constexpr uint64_t kStagingChunkSize = utils::MegaBytes(64u); //

/* Max size of the staging buffer used to upload images (copied by batches). */
constexpr uint64_t kImageStagingBudget = utils::MegaBytes(256u); //

/* Release host image once they've been upload [todo: switch to external option]. */
constexpr bool kReleaseHostImageAfterUpload{ true };

/* Staging buffer owned by the caller (instead of tracked by the allocator). */
gpu::Buffer CreateUploadStaging(RenderContext const& context, uint64_t bytesize) {
  return context.createBuffer(
    bytesize,
    VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
    VMA_MEMORY_USAGE_AUTO,
    VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT
  );
}

assets::MaterialProxy MakeDefaultMaterialProxy() {
  assets::MaterialProxy proxy{
      .pbr_mr = {
        .basecolor_factor = vec4(1.0f),
        .metallic_factor  = 1.0f,
        .roughness_factor = 1.0f,
      },
  };
  return proxy;
}

}

/* -------------------------------------------------------------------------- */

bool GpuPool::setup(
  RenderContext const& context,
  MaterialFxRegistry& fx_registry,
  Settings const& settings
) {
  LOG_CHECK(settings.vertex_capacity > 0);

  context_ptr_ = &context;
  registry_ptr_ = &fx_registry;
  settings_ = settings;

  // --------------

  VkBufferUsageFlags extra_flags = 0
    | VK_BUFFER_USAGE_TRANSFER_SRC_BIT
    | VK_BUFFER_USAGE_TRANSFER_DST_BIT
    | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT
    | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT
  ;

  if (settings.ray_tracing) {
    extra_flags |= VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
  }

  auto const& allocator = context.allocator();
  auto const max_alloc_size = context.max_buffer_allocation_size();

  auto allocHeap = [&](Heap& heap, size_t alloc_size, VkBufferUsageFlags flag){
    if (alloc_size <= 0) {
      return;
    }
    heap.capacity = std::min(alloc_size, max_alloc_size);
    heap.usage    = flag | extra_flags;
    heap.buffer   = allocator.createBuffer(
      heap.capacity, heap.usage, VMA_MEMORY_USAGE_GPU_ONLY
    );
    heap.vblock   = allocator.createVirtualBlock(heap.capacity);
  };

  allocHeap(vertex_, settings.vertex_capacity, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
  allocHeap(index_,  settings.index_capacity, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);

  if (!vertex_.buffer.valid()) {
    return false;
  }

  // --------------

  if (settings_.max_textures > 0u) {
    texture_vblock_ = allocator.createVirtualBlock(settings_.max_textures); //
  }

  // Default textures binding setup.
  constexpr uint32_t kNumDefaultTextures = 5u;
  if (settings_.max_textures >= kNumDefaultTextures)
  {
    std::vector<assets::ImageData> defaults{};
    defaults.reserve(kNumDefaultTextures);
    defaults.emplace_back(255, 255, 255, 255);  // basecolor
    defaults.emplace_back(128, 128, 255, 255);  // normal
    defaults.emplace_back(255, 255, 255, 255);  // occlusion
    defaults.emplace_back(  0,   0,   0,   0);  // emissive
    defaults.emplace_back(  0, 255,   0,   0);  // roughness_metallic

    std::vector<uint32_t> image_slot{}, owned{};
    VkDeviceSize first{};
    if (!uploadImages(defaults, image_slot, owned)
     || !allocator.allocateVirtual(texture_vblock_, kNumDefaultTextures, 1u, &default_texture_alloc_, &first)) {
      return false;
    }

    fallback_image_slot_ = image_slot[0];
    assets::Sampler const default_sampler{};
    uint32_t first_u32 = static_cast<uint32_t>(first);
    for (uint32_t i = 0; i < kNumDefaultTextures; ++i) {
      writeTextureDescriptor(first_u32 + i, image_slot[i], default_sampler);
    }
    default_binding_ = {
      .basecolor          = first_u32 + 0,
      .normal             = first_u32 + 1,
      .occlusion          = first_u32 + 2,
      .emissive           = first_u32 + 3,
      .roughness_metallic = first_u32 + 4,
    };
  }

  return true;
}

// ----------------------------------------------------------------------------

void GpuPool::release() {
  if (!context_ptr_) {
    return;
  }
  context_ptr_->deviceWaitIdle();

  auto const& allocator = context_ptr_->allocator();

  for (auto& slot : slots_) {
    if (slot.alive) {
      freeDeviceResources(slot.asset);
      slot.alive = false;
    }
  }

  if (default_texture_alloc_ != VK_NULL_HANDLE) {
    allocator.freeVirtual(texture_vblock_, default_texture_alloc_);
  }

  for (auto& img : images_) {
    if (img.valid()) {
      context_ptr_->destroyImage(img);
    }
  }

  allocator.destroyVirtualBlock(texture_vblock_);
  allocator.destroyVirtualBlock(vertex_.vblock);
  allocator.destroyVirtualBlock(index_.vblock);
  allocator.destroyBuffer(vertex_.buffer);
  allocator.destroyBuffer(index_.buffer);

  *this = {};
}

// ----------------------------------------------------------------------------

void GpuPool::buildBLAS(DeviceAsset& da) {
  if (!accel::BuildBLAS(*context_ptr_, vertex_.buffer, index_.buffer, settings_.attribute_locations, da)) {
    LOGW("GpuPool: some meshes could not get a BLAS and will be ignored by ray tracing.");
  }
}

// ----------------------------------------------------------------------------

bool GpuPool::setRayTracingEnabled(bool enabled) {
  if (enabled == ray_tracing_enabled_) {
    return true;
  }
  if (enabled && !settings_.ray_tracing) {
    LOGE("GpuPool: ray tracing is not supported (Settings::ray_tracing is false).");
    return false;
  }
  ray_tracing_enabled_ = enabled;

  // A TLAS of a frame in flight may reference these BLAS.
  context_ptr_->deviceWaitIdle();

  for (auto& slot : slots_) {
    if (!slot.alive) {
      continue;
    }
    if (enabled) {
      buildBLAS(slot.asset);
    } else {
      accel::DestroyBLAS(*context_ptr_, slot.asset);
    }
  }
  return true;
}

// ----------------------------------------------------------------------------

AssetHandle GpuPool::uploadAsset(assets::Asset&& asset) {
  if (!context_ptr_ || !registry_ptr_) {
    LOGE("GpuPool::uploadAsset called before setup.");
    return {};
  }
  auto const& allocator = context_ptr_->allocator();

  DeviceAsset da{
    // .prefab = asset.prefab
  };

  auto fail = [&](char const* reason) {
    LOGE("GpuPool::uploadAsset: {}", reason);
    freeDeviceResources(da);
    return AssetHandle{};
  };

  // 1. Layout every mesh inside one vertex range and one index range (relative offsets).
  std::vector<MeshBufferRange> rel(asset.meshes.size());
  uint64_t vsize = 0u, isize = 0u;
  for (size_t i = 0; i < asset.meshes.size(); ++i) {
    auto const& mesh = asset.meshes[i];
    vsize = utils::AlignTo(vsize, kVertexAlignment);
    isize = utils::AlignTo(isize, kIndexAlignment);
    rel[i].vertex = { vsize, mesh.vertices_bytesize() };
    rel[i].index  = { isize, mesh.indices_bytesize() };
    vsize += mesh.vertices_bytesize();
    isize += mesh.indices_bytesize();
  }

  // 2. Reserve space (vertices, indices, texture slots).
  VkDeviceSize voffset = 0u, ioffset = 0u, toffset = 0u;
  if (vsize > 0u && !allocateRange(HeapKind::Vertex, vsize, &da.vertex_alloc, &voffset)) {
    return fail("vertex buffer capacity exceeded.");
  }
  if (isize > 0u && !allocateRange(HeapKind::Index, isize, &da.index_alloc, &ioffset)) {
    return fail("index buffer capacity exceeded.");
  }
  uint32_t const tsize = static_cast<uint32_t>(asset.textures.size());
  if (tsize > 0u && !allocator.allocateVirtual(texture_vblock_, tsize, 1u, &da.texture_alloc, &toffset)) {
    return fail("texture slots exhausted.");
  }
  da.buffer_range = {
    .vertex = {voffset, vsize},
    .index  = {ioffset, isize}
  };
  da.first_texture = static_cast<uint32_t>(toffset);
  da.texture_count = tsize;

  // 3. Images (device copies). Empty/failed host images get no slot.
  std::vector<uint32_t> image_slot{};
  if (!uploadImages(asset.images, image_slot, da.image_slots)) {
    return fail("image upload failed.");
  }

  // 3b. Fallback material for primitives without one. Appended once, as a
  //     proxy and a ref together, so both arrays stay one-to-one.
  bool const needs_default_material = std::any_of(
    asset.meshes.begin(), asset.meshes.end(),
    [](assets::Mesh const& m) {
      return m.primitive_materials_index.size() < m.primitive_count();
    }
  );
  uint32_t const default_material = static_cast<uint32_t>(asset.materials.size());
  if (needs_default_material) {
    asset.materials.push_back(MakeDefaultMaterialProxy());
    asset.material_refs.push_back({
      .model       = assets::MaterialModel::PBRMetallicRoughness,  // (glTF default)
      .proxy_index = default_material,
    });
  }

  // 4. Rebase material texture bindings (if none fallback to default 'sentinel')
  for (auto& proxy : asset.materials) {
    auto rebase = [&](uint32_t& b, uint32_t fallback) {
      b = (b == kInvalidIndexU32) ? fallback : da.first_texture + b;
    };
    auto& b = proxy.bindings;
    rebase(b.basecolor,          default_binding_.basecolor);
    rebase(b.normal,             default_binding_.normal);
    rebase(b.occlusion,          default_binding_.occlusion);
    rebase(b.emissive,           default_binding_.emissive);
    rebase(b.roughness_metallic, default_binding_.roughness_metallic);
  }

  //---------------------------------------------------
  // 5. Device meshes, absolute offsets.
  // (previously initializeSubmeshDescriptors)
  auto const& locations = settings_.attribute_locations;
  da.meshes.resize(asset.meshes.size());
  for (size_t i = 0; i < asset.meshes.size(); ++i) {
    auto const& mesh = asset.meshes[i];
    auto& dm = da.meshes[i];

    dm.buffer_range = {
      .vertex = { voffset + rel[i].vertex.offset, rel[i].vertex.size },
      .index = { ioffset + rel[i].index.offset,  rel[i].index.size  },
    };
    dm.topology = ToVkPrimitiveTopology(mesh.topology());

    for (uint32_t p = 0; p < mesh.primitive_count(); ++p) {
      auto const& prim = mesh.primitive(p);

      auto const pos = prim.bufferOffsets.find(Geometry::AttributeType::Position);
      if (pos == prim.bufferOffsets.end()) {
        return fail("malformed mesh (no position).");
      }

      uint32_t const material = (p < mesh.primitive_materials_index.size())
        ? mesh.primitive_materials_index[p]
        : default_material;
      if (material >= asset.materials.size()) {
        return fail("primitive references an unknown material.");
      }

      // Skinnning block, placed after the main one by the loader (with restrctured attribs).
      auto const skin = prim.bufferOffsets.find(Geometry::AttributeType::Joints);
      uint64_t const skin_vertex_offset = (skin != prim.bufferOffsets.end())
        ? dm.buffer_range.vertex.offset + skin->second
        : kInvalidIndexU64;

      uint64_t const morph_offset = (prim.morphTargetCount > 0u)
          ? dm.buffer_range.vertex.offset + prim.morphOffset
          : kInvalidIndexU64;

      dm.submeshes.push_back({
        .draw_descriptor = {
          .vertexInput = CreateVertexInputDescriptor(
            mesh,
            dm.buffer_range.vertex.offset,
            prim.bufferOffsets,
            locations
          ),
          .indexType     = ToVkIndexType(mesh.index_format()),
          .indexOffset   = dm.buffer_range.index.offset + prim.indexOffset,
          .vertexOffset  = dm.buffer_range.vertex.offset + pos->second,
          .indexCount    = prim.indexCount,
          .vertexCount   = prim.vertexCount,
          .instanceCount = 1u,
        },
        .asset_material_index = material, //
        .skin_vertex_offset = skin_vertex_offset,
        .morph_offset = morph_offset,
        .morph_count = prim.morphTargetCount,
      });
    }
  }
  //---------------------------------------------------

  // 6. Copy geometry to the device.
  if (!uploadGeometry(asset, rel, da)) {
    return fail("geometry upload failed.");
  }

  // 7. Texture descriptors.
  for (uint32_t t = 0; t < tsize; ++t) {
    auto const& tex = asset.textures[t];
    uint32_t slot = (tex.host_image_index < image_slot.size())
                  ? image_slot[tex.host_image_index]
                  : kInvalidIndexU32;
    if (slot == kInvalidIndexU32) {
      slot = fallback_image_slot_;
    }
    writeTextureDescriptor(da.first_texture + t, slot, tex.sampler);
  }

  // 8. Materials.
  {
    if (auto const model = context_ptr_->default_material_model();
        model != assets::MaterialModel::Unknown) {
      for (auto& ref : asset.material_refs) {
        ref.model = model;
      }
    }
    auto const entries = registry_ptr_->add(asset.materials, asset.material_refs);
    if (entries.size() != asset.material_refs.size()) {
      return fail("material registration failed.");
    }
    da.materials.reserve(entries.size());
    for (size_t i = 0; i < entries.size(); ++i) {
      auto const& ref = asset.material_refs[i];
      da.materials.push_back({
        .fx = entries[i].fx,
        .states = ref.states,
        .material_index = entries[i].material_index,
        .double_sided = asset.materials[ref.proxy_index].double_sided,
      });
    }
  }

  // 9. [optionnal] Build the Bottom level acceleration structures.
  if (ray_tracing_enabled_) {
    buildBLAS(da);
  }

  // 10. Publish in a slot.
  uint32_t index;
  if (!free_slots_.empty()) {
    index = free_slots_.back();
    free_slots_.pop_back();
  } else {
    index = static_cast<uint32_t>(slots_.size());
    slots_.emplace_back();
  }
  auto& slot = slots_[index];
  slot.asset = std::move(da);
  slot.alive = true;

  return AssetHandle{ index, slot.generation };
}

// ----------------------------------------------------------------------------

bool GpuPool::releaseAsset(AssetHandle h) {
  // -------------------------------------------------------------
  // When an asset is deleted, it isn't immediately wiped or re-indexed.
  // Instead, its slot is marked dead, its generation is incremented
  // (invalidating any old handles out in the wild), and its index is
  // pushed back onto free_slots_ for future recycling.
  // -------------------------------------------------------------

  auto* da = find(h);

  if (!da) {
    LOGW("GpuPool::releaseAsset: stale or invalid handle.");
    return false;
  }

  // Simple and safe for now (TODO: "FrameGarbage" to replaces this later).
  context_ptr_->deviceWaitIdle();
  freeDeviceResources(*da);   // frees ranges + images, resets *da

  auto& slot = slots_[h.index];
  slot.alive = false;
  ++slot.generation;
  free_slots_.push_back(h.index);

  return true;
}

// ----------------------------------------------------------------------------

DeviceAsset const* GpuPool::find(AssetHandle h) const {
  if (!h.valid() || h.index >= slots_.size()) {
    return nullptr;
  }
  auto const& slot = slots_[h.index];
  return (slot.alive && slot.generation == h.generation) ? &slot.asset : nullptr;
}

DeviceAsset* GpuPool::find(AssetHandle h) {
  return const_cast<DeviceAsset*>(std::as_const(*this).find(h));
}

/* -------------------------------------------------------------------------- */

bool GpuPool::uploadImages(
  std::span<assets::ImageData> images,
  std::vector<uint32_t>& out_slots,
  std::vector<uint32_t>& owned_slots
) {
  out_slots.assign(images.size(), kInvalidIndexU32);

#if !defined(NDEBUG)
  // Check the device-local budget before creating anything
  // (approx. base level + a third more when mipmaps are generated).
  {
    uint64_t needed = 0u;
    for (auto const& img : images) {
      if (!img.pixels() || img.width <= 0 || img.height <= 0) {
        continue;
      }
      uint64_t const bytes = img.bytesize();
      needed += context_ptr_->generate_mipmaps() ? (bytes + bytes / 3u) : bytes;
    }
    uint64_t const left = context_ptr_->allocator().getDeviceLocalBudgetLeft();
    if (needed > left) {
      LOGW(
        "GpuPool: images need ~{} MiB of device memory (+33% estimate), VMA reports only {} MiB are left.",
        utils::fmt_mib(needed),
        utils::fmt_mib(left)
      );
    }
  }
#endif

  struct Item {
    uint32_t host;
    uint32_t slot;
    uint64_t staging_offset;
    VkExtent3D extent;
    uint32_t levels;
  };
  std::vector<Item> items{};

  // 1. Device images.
  for (uint32_t i = 0; i < images.size(); ++i) {
    auto const& img = images[i];
    if (!img.pixels() || img.width <= 0 || img.height <= 0) {
      continue;
    }

    VkExtent3D const extent{ uint32_t(img.width), uint32_t(img.height), 1u };
    VkFormat const format = img.srgb ? VK_FORMAT_R8G8B8A8_SRGB
                                     : VK_FORMAT_R8G8B8A8_UNORM;

    bool const use_mips = context_ptr_->generate_mipmaps()
                       && context_ptr_->supportsMipmapGeneration(format);

    uint32_t const levels = use_mips
                          ? utils::MipLevelCount(extent.width, extent.height)
                          : 1u;

    VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT
                            | VK_IMAGE_USAGE_TRANSFER_DST_BIT
                            ;
    if (levels > 1u) {
      usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    }

    auto device_image = context_ptr_->createImage2D(
      extent.width,
      extent.height,
      1u,
      levels,
      format,
      VK_SAMPLE_COUNT_1_BIT,
      usage,
      ""
    );

    uint32_t slot;
    if (!free_images_.empty()) {
      slot = free_images_.back();
      free_images_.pop_back();
      images_[slot] = device_image;
    } else {
      slot = uint32_t(images_.size());
      images_.push_back(device_image);
    }

    out_slots[i] = slot;
    owned_slots.push_back(slot);
    items.push_back({
      .host = i,
      .slot = slot,
      .staging_offset = 0u,
      .extent = extent,
      .levels = levels
    });
  }
  if (items.empty()) {
    return true;
  }

  // 2. Split the items in batches fitting the staging budget.
  //    An image bigger than the budget gets a batch of its own.
  struct Batch {
    size_t   begin;      // first item
    size_t   end;        // past-the-end item
    uint64_t bytesize;   // staging bytes used
  };
  std::vector<Batch> batches{};
  uint64_t staging_size = 0u;
  uint64_t total_size = 0u;

  for (size_t i = 0; i < items.size(); ++i) {
    uint64_t const size = utils::AlignTo(uint64_t(images[items[i].host].bytesize()), 16u);

    if (batches.empty()
     || (batches.back().bytesize + size) > kImageStagingBudget) {
      batches.push_back({ i, i, 0u });
    }
    auto& batch = batches.back();
    items[i].staging_offset = batch.bytesize;
    batch.bytesize += size;
    batch.end = i + 1u;

    staging_size = std::max(staging_size, batch.bytesize);
    total_size += size;
  }

  LOGI(
    "GpuPool: uploading {} image(s) ({} MiB) in {} batch(es), staging {} MiB.",
    items.size(),
    utils::fmt_mib(total_size),
    batches.size(),
    utils::fmt_mib(staging_size)
  );

  // 3. One staging buffer, reused by every batch.
  auto const staging = CreateUploadStaging(*context_ptr_, staging_size);
  if (!staging.valid()) {
    LOGE("GpuPool: failed to create the image staging buffer ({} MiB).",
      utils::fmt_mib(staging_size)
    );
    return false;
  }

  VkImageLayout const transfer     = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
  VkImageLayout const final_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

  for (auto const& batch : batches) {
    std::byte* dst{};
    context_ptr_->mapMemory(staging, (void**)&dst);
    for (size_t i = batch.begin; i < batch.end; ++i) {
      auto const& img = images[items[i].host];
      std::memcpy(dst + items[i].staging_offset, img.pixels(), img.bytesize());
    }
    context_ptr_->unmapMemory(staging);

    // Mip generation use *blits* which the Transfer queue might not support
    // (as it require Graphics capabilities) so the Main queue is used.
    auto cmd = context_ptr_->createTransientCommandEncoder(Context::TargetQueue::Main);
    for (size_t i = batch.begin; i < batch.end; ++i) {
      auto const& it = items[i];
      auto const& image = images_[it.slot];

      VkBufferImageCopy const copy{
        .bufferOffset = it.staging_offset,
        .imageSubresource = {
          .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
          .layerCount = 1u
        },
        .imageExtent = it.extent,
      };

      cmd.transitionColorImages(
        { image }, VK_IMAGE_LAYOUT_UNDEFINED, transfer, 1u, it.levels
      );
      cmd.copyBufferToImage(staging, image, copy, transfer);

      if (it.levels > 1u) {
        cmd.generateMipmaps(
          image, { it.extent.width, it.extent.height }, it.levels, final_layout
        );
      } else {
        cmd.transitionColorImages({ image }, transfer, final_layout);
      }
    }
    context_ptr_->finishTransientCommandEncoder(cmd);

    if constexpr (kReleaseHostImageAfterUpload) {
      for (size_t i = batch.begin; i < batch.end; ++i) {
        images[items[i].host].release();
      }
    }
  }

  context_ptr_->destroyBuffer(staging);
  return true;
}

// ----------------------------------------------------------------------------

bool GpuPool::allocateRange(
  HeapKind kind,
  uint64_t size,
  VmaVirtualAllocation* out_alloc,
  VkDeviceSize* out_offset
) {
  auto const& allocator = context_ptr_->allocator();
  bool const is_vertex = (kind == HeapKind::Vertex);
  uint64_t const alignment = is_vertex ? kVertexAlignment : kIndexAlignment;

  // (the will block changes when the heap is relocated)
  auto const block = [&] {
    return is_vertex ? vertex_.vblock : index_.vblock;
  };

  if (allocator.allocateVirtual(block(), size, alignment, out_alloc, out_offset)) {
    return true;
  }
  if (!settings_.growable || !relocate(kind, size)) {
    return false;
  }
  return allocator.allocateVirtual(block(), size, alignment, out_alloc, out_offset);
}

// ----------------------------------------------------------------------------

bool GpuPool::relocate(HeapKind kind, uint64_t requested) {
  auto const& allocator = context_ptr_->allocator();
  bool const is_vertex = (kind == HeapKind::Vertex);

  auto &heap = is_vertex ? vertex_ : index_;

  char const* name = is_vertex ? "vertex" : "index";
  uint64_t const align = is_vertex ? kVertexAlignment : kIndexAlignment;

  auto const range_of = [&](DeviceAsset& da) -> BufferRange& {
    return is_vertex ? da.buffer_range.vertex : da.buffer_range.index;
  };
  auto const alloc_of = [&](DeviceAsset& da) -> VmaVirtualAllocation& {
    return is_vertex ? da.vertex_alloc : da.index_alloc;
  };

  // 1. New capacity : live content + request, doubling the current one.
  uint64_t needed = utils::AlignTo(requested, align);
  for (auto& slot : slots_) {
    if (slot.alive && alloc_of(slot.asset) != VK_NULL_HANDLE) {
      needed += utils::AlignTo(range_of(slot.asset).size, align);
    }
  }
  uint64_t new_capacity = std::max<uint64_t>(heap.capacity, align);
  while (new_capacity < needed) {
    new_capacity *= 2u;
  }
  new_capacity = std::min<uint64_t>(new_capacity, context_ptr_->max_buffer_allocation_size());
  if (new_capacity < needed) {
    LOGE("GpuPool: the {} buffer would need {} MiB, above the device limit ({} MiB).",
         name, needed >> 20, new_capacity >> 20);
    return false;
  }

  // 2. Fresh buffer + block, every live asset is packed in it.
  context_ptr_->deviceWaitIdle();

  auto new_buffer = allocator.createBuffer(
    new_capacity, heap.usage, VMA_MEMORY_USAGE_GPU_ONLY
  );
  if (!new_buffer.valid()) {
    LOGE("GpuPool: failed to grow the {} buffer to {} MiB.", name, new_capacity >> 20);
    return false;
  }
  auto new_vblock = allocator.createVirtualBlock(new_capacity);

  struct Move {
    DeviceAsset* asset;
    VmaVirtualAllocation alloc;
    uint64_t from;
    uint64_t to;
    uint64_t size;
  };
  std::vector<Move> moves{};

  auto const rollback = [&] {
    for (auto const& m : moves) {
      allocator.freeVirtual(new_vblock, m.alloc);
    }
    allocator.destroyVirtualBlock(new_vblock);
    allocator.destroyBuffer(new_buffer);
    return false;
  };

  for (auto& slot : slots_) {
    if (!slot.alive || alloc_of(slot.asset) == VK_NULL_HANDLE) {
      continue;
    }
    auto const& range = range_of(slot.asset);
    VmaVirtualAllocation alloc{};
    VkDeviceSize offset{};
    if (!allocator.allocateVirtual(new_vblock, range.size, align, &alloc, &offset)) {
      LOGE("GpuPool: failed to repack the {} buffer.", name);
      return rollback();
    }
    moves.push_back({&slot.asset, alloc, range.offset, offset, range.size});
  }

  // 3. Copy the live ranges on the device.
  if (!moves.empty() && heap.buffer.valid()) {
    auto cmd = context_ptr_->createTransientCommandEncoder(Context::TargetQueue::Transfer);
    for (auto const& m : moves) {
      cmd.copyBufferToBuffer(heap.buffer, m.from, new_buffer, m.to, m.size);
    }
    cmd.pipelineBufferBarriers({{
      .srcStageMask  = VK_PIPELINE_STAGE_TRANSFER_BIT,
      .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
      .dstStageMask  = VK_PIPELINE_STAGE_VERTEX_INPUT_BIT,
      .dstAccessMask = is_vertex ? VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT
                                 : VK_ACCESS_INDEX_READ_BIT,
      .buffer = new_buffer.buffer,
      .offset = 0u,
      .size   = VK_WHOLE_SIZE,
    }});
    context_ptr_->finishTransientCommandEncoder(cmd);
  }

  // 4. Commit (swap the allocations, patch the offsets, replace the heap)
  for (auto& m : moves) {
    allocator.freeVirtual(heap.vblock, alloc_of(*m.asset));
    alloc_of(*m.asset) = m.alloc;

    int64_t const delta = static_cast<int64_t>(m.to) - static_cast<int64_t>(m.from);
    if (is_vertex) {
      m.asset->rebaseVertexOffsets(delta);
    } else {
      m.asset->rebaseIndexOffsets(delta);
    }
  }
  allocator.destroyVirtualBlock(heap.vblock);
  allocator.destroyBuffer(heap.buffer);

  heap.buffer   = new_buffer;
  heap.vblock   = new_vblock;
  heap.capacity = new_capacity;
  ++generation_;

  LOGI("GpuPool: {} buffer relocated to {} MiB ({} asset(s) moved).",
       name, new_capacity >> 20, moves.size());
  return true;
}

// ----------------------------------------------------------------------------

bool GpuPool::uploadGeometry(
  assets::Asset const& asset,
  std::vector<MeshBufferRange> const& rel,
  DeviceAsset const& da
) {
  uint64_t const vsize = da.buffer_range.vertex.size;
  uint64_t const isize = da.buffer_range.index.size;
  if (vsize == 0u) {
    return true;
  }

  // One staging buffer reused for every chunk.
  // Each submission is waited for, so it is free again when the next chunk is written.
  uint64_t const staging_size = std::min(std::max(vsize, isize), kStagingChunkSize);
  auto const staging = CreateUploadStaging(*context_ptr_, staging_size);
  if (!staging.valid()) {
    LOGE("GpuPool: failed to create the staging buffer.");
    return false;
  }

  auto const copy = [&](
    gpu::Buffer const& dst,
    uint64_t dst_offset,
    void const* src,
    uint64_t bytesize,
    VkAccessFlags2 dst_access
  ) {
    auto const* bytes = static_cast<std::byte const*>(src);

    for (uint64_t done = 0u; done < bytesize;) {
      uint64_t const n = std::min(bytesize - done, staging_size);
      context_ptr_->writeBuffer(staging, 0u, bytes + done, 0u, n);

      auto cmd = context_ptr_->createTransientCommandEncoder(Context::TargetQueue::Transfer);
      cmd.copyBufferToBuffer(staging, 0u, dst, dst_offset + done, n);
      cmd.pipelineBufferBarriers({{
        .srcStageMask  = VK_PIPELINE_STAGE_TRANSFER_BIT,
        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .dstStageMask  = VK_PIPELINE_STAGE_VERTEX_INPUT_BIT,
        .dstAccessMask = dst_access,
        .buffer = dst.buffer,
        .offset = dst_offset + done,
        .size   = n,
      }});
      context_ptr_->finishTransientCommandEncoder(cmd);

      done += n;
    }
  };

  for (size_t i = 0; i < asset.meshes.size(); ++i) {
    auto const& mesh = asset.meshes[i];

    if (mesh.vertices_bytesize() > 0u) {
      copy(
        vertex_.buffer,
        da.buffer_range.vertex.offset + rel[i].vertex.offset,
        mesh.vertices().data(),
        mesh.vertices_bytesize(),
        VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT
      );
    }
    if (isize > 0u && mesh.indices_bytesize() > 0u) {
      copy(
        index_.buffer,
        da.buffer_range.index.offset + rel[i].index.offset,
        mesh.indices().data(),
        mesh.indices_bytesize(),
        VK_ACCESS_INDEX_READ_BIT
      );
    }
  }

  context_ptr_->destroyBuffer(staging);
  return true;
}

// ----------------------------------------------------------------------------

void GpuPool::writeTextureDescriptor(
  uint32_t texture_slot,
  uint32_t image_slot,
  assets::Sampler const& sampler
) {
  context_ptr_->descriptor_registry().updateSceneTexture(texture_slot, {
    .sampler = context_ptr_->sampler_pool().convert(sampler),
    .imageView = images_[image_slot].view,
    .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
  });
}

// ----------------------------------------------------------------------------

void GpuPool::freeDeviceResources(DeviceAsset& da) {
  if (!context_ptr_) {
    return;
  }
  auto const& allocator = context_ptr_->allocator();

  accel::DestroyBLAS(*context_ptr_, da);

  if (da.vertex_alloc != VK_NULL_HANDLE) {
    allocator.freeVirtual(vertex_.vblock,  da.vertex_alloc);
  }
  if (da.index_alloc != VK_NULL_HANDLE) {
    allocator.freeVirtual(index_.vblock,   da.index_alloc);
  }
  if (da.texture_alloc != VK_NULL_HANDLE) {
    allocator.freeVirtual(texture_vblock_, da.texture_alloc);
  }
  for (uint32_t slot : da.image_slots) {
    context_ptr_->destroyImage(images_[slot]);
    images_[slot] = {};
    free_images_.push_back(slot);
  }
  da = {};
}

/* -------------------------------------------------------------------------- */
