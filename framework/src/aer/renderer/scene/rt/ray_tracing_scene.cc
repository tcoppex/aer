#include "aer/renderer/scene/rt/ray_tracing_scene.h"

#include <algorithm>
#include <cstring>

#include "aer/gpu/command_encoder.h"
#include "aer/renderer/render_context.h"
#include "aer/renderer/scene/skinning.h"
#include "aer/renderer/resources/gpu_pool.h"
#include "aer/renderer/scene/rt/blas_builder.h"

#include "aer/world/animation/system/animation_components.h" //

/* -------------------------------------------------------------------------- */

namespace {

// Vulkan expects a row-major 3x4 matrix, lina is column-major.
void ToVkTransformMatrix(mat4 const& m, VkTransformMatrixKHR& out) {
  for (int row = 0; row < 3; ++row) {
    for (int col = 0; col < 4; ++col) {
      out.matrix[row][col] = static_cast<float>(m[col][row]);
    }
  }
}

}

/* -------------------------------------------------------------------------- */

void RayTracingScene::setup(
  RenderContext const& ctx,
  GpuPool& pool,
  uint32_t frames_in_flight
) {
  context_ptr_ = &ctx;
  pool_ptr_ = &pool;
  frames_in_flight_ = frames_in_flight;
}

// ----------------------------------------------------------------------------

void RayTracingScene::release() {
  if (context_ptr_ == nullptr) {
    return;
  }
  releaseFrames();
  *this = {};
}

// ----------------------------------------------------------------------------

void RayTracingScene::set_enabled(bool enabled) {
  enabled_ = enabled;
  if (!enabled) {
    instances_.clear();
    geometries_.clear();
    prev_instances_.clear();
    prev_geometries_.clear();
    dynamic_instances_.clear();
    releaseFrames();
  }
  ++version_;
}

// ----------------------------------------------------------------------------

void RayTracingScene::collect(ecs::Hierarchy& scene, Skinning const& skinning) {
  if (!enabled_) {
    return;
  }
  using namespace ecs::component;

  // Keep last frame's content to detect changes, reuse its storage.
  std::swap(instances_,  prev_instances_);
  std::swap(geometries_, prev_geometries_);
  instances_.clear();
  geometries_.clear();
  dynamic_instances_.clear();

  auto const vertex_base = pool_ptr_->vertex_buffer().address;
  auto const index_base  = pool_ptr_->index_buffer().address;

  scene.each<GlobalTransform, Renderable>(
    [&](entt::entity entity, GlobalTransform const& global, Renderable const& renderable) {
      auto const* da = pool_ptr_->find(renderable.asset);
      if (!da || (renderable.mesh_index >= da->meshes.size())) {
        return;
      }
      auto const& mesh = da->meshes[renderable.mesh_index];
      if (!mesh.has_blas()) {
        return;
      }

      // instanceCustomIndex is 24 bits.
      auto const first = static_cast<uint32_t>(geometries_.size());
      if (first + mesh.submeshes.size() > 0x00FFFFFFu) {
        return;
      }

      for (auto const& submesh : mesh.submeshes) {
        auto const& desc = submesh.draw_descriptor;

        DeviceMaterial const* material = (submesh.asset_material_index < da->materials.size())
          ? &da->materials[submesh.asset_material_index]
          : nullptr;
        bool const has_material = material
                               && material->fx
                               // && material->fx->ray_tracing_compatible()
                               ;

        auto record = material_shader_interop::RTGeometryData{
          .vertex_address   = vertex_base + desc.vertexOffset,
          .index_address    = index_base + desc.indexOffset,
          .material_address = has_material ? material->fx->material_buffer_address() : 0u,
          .material_index   = has_material ? material->material_index : 0u,
          .index_is_u16     = (desc.indexType == VK_INDEX_TYPE_UINT16) ? 1u : 0u,
        };
        geometries_.push_back(record);
      }

      auto instance = VkAccelerationStructureInstanceKHR{
        .instanceCustomIndex = first,
        .mask = 0xFF,
        .flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR,
        .accelerationStructureReference = mesh.blas.address,
      };
      ToVkTransformMatrix(global.worldMatrix, instance.transform);

      auto const instance_index = static_cast<uint32_t>(instances_.size());
      instances_.push_back(instance);

      // Add skinned entities to the dynamic instances.
      if (auto const first_job = skinning.first_job(entity); first_job != Skinning::kNoJob) {
        dynamic_instances_.push_back({
          .entity = entity,
          .asset = da,
          .mesh = &mesh,
          .instance_index = instance_index,
          .first_geometry = first,
          .first_job = first_job,
        });
      }
    }
  );

  // ---------------------
  // Bump the version when anything changed.
  auto same = [](auto const& a, auto const& b) {
    return (a.size() == b.size())
        && (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(a[0])) == 0);
  };
  if (!same(instances_, prev_instances_)
   || !same(geometries_, prev_geometries_)
   || !dynamic_instances_.empty()) {
    ++version_;
  }
  // ---------------------
}

// ----------------------------------------------------------------------------

void RayTracingScene::record(
  CommandEncoder const& cmd,
  Skinning const& skinning,
  uint32_t ring_slot
) {
  if (!enabled_ || instances_.empty()) {
    return;
  }
  if (frames_.size() != frames_in_flight_) {
    frames_.resize(frames_in_flight_);
  }
  LOG_CHECK(ring_slot < frames_.size());
  auto& f = frames_[ring_slot];

  // this slot's TLAS is already up to date
  if (f.built_version == version_) {
    return;
  }
  if (!ensureFrame(f)) {
    LOGE("RayTracingScene: failed to allocate ray tracing resources.");
    return;
  }

  // Patches RT instances & geometries before they are written.
  recordDynamicBLAS(cmd, skinning, f);

  context_ptr_->writeBuffer(
    f.instances, 0u,
    instances_.data(), 0u,
    instances_.size() * sizeof(instances_[0])
  );
  context_ptr_->writeBuffer(
    f.geometry_table, 0u,
    geometries_.data(), 0u,
    geometries_.size() * sizeof(geometries_[0])
  );

  VkAccelerationStructureGeometryKHR const geometry{
    .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
    .geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR,
    .geometry = {
      .instances = {
        .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR,
        .arrayOfPointers = VK_FALSE,
        .data = { .deviceAddress = f.instances.address },
      }
    },
  };
  VkAccelerationStructureBuildGeometryInfoKHR const build_info{
    .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR,
    .type  = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR,
    .flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR,
    .mode  = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR,
    .dstAccelerationStructure = f.tlas.handle,
    .geometryCount = 1u,
    .pGeometries = &geometry,
    .scratchData = { .deviceAddress = f.tlas_scratch.address },
  };
  f.instance_count = static_cast<uint32_t>(instances_.size());
  VkAccelerationStructureBuildRangeInfoKHR const range{
    .primitiveCount = f.instance_count
  };
  auto const* range_ptr = &range;

  vkCmdBuildAccelerationStructuresKHR(cmd.handle(), 1u, &build_info, &range_ptr);

  // TLAS build -> ray tracing shaders reading it.
  VkMemoryBarrier2 const barrier{
    .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
    .srcStageMask  = VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
    .srcAccessMask = VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR,
    .dstStageMask  = VK_PIPELINE_STAGE_2_RAY_TRACING_SHADER_BIT_KHR
                   | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,   // (hybrid raster + ray queries)
    .dstAccessMask = VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR
                   | VK_ACCESS_2_SHADER_STORAGE_READ_BIT,
  };
  VkDependencyInfo const dependency{
    .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
    .memoryBarrierCount = 1u,
    .pMemoryBarriers = &barrier,
  };
  vkCmdPipelineBarrier2(cmd.handle(), &dependency);

  f.built_version = version_;
}

// ----------------------------------------------------------------------------

RayTracingView RayTracingScene::view(
  uint32_t ring_slot,
  VkDeviceAddress frame_data_address
) const {
  if (!enabled_ || ring_slot >= frames_.size()) {
    return {};
  }
  auto const& f = frames_[ring_slot];

  // Only expose a TLAS that was built for the current content, this frame.
  if ((f.tlas.handle == VK_NULL_HANDLE) || (f.built_version != version_)) {
    return {};
  }
  return {
    .tlas = f.tlas.handle,
    .geometry_table_address = f.geometry_table.address,
    .frame_data_address = frame_data_address,
    .generation = version_,
  };
}

// ----------------------------------------------------------------------------

void RayTracingScene::releaseFrames() {
  for (auto& f : frames_) {
    accel::Destroy(*context_ptr_, f.tlas);
    for (auto& [_, s] : f.dynamic.blas) {
      accel::Destroy(*context_ptr_, s.blas);
    }
    f.dynamic.blas.clear();
    for (auto* b : {
      &f.tlas_scratch,
      &f.instances,
      &f.geometry_table,
      &f.dynamic.scratch
    }) {
      if (b->valid()) {
        context_ptr_->destroyBuffer(*b);
      }
    }
  }
  frames_.clear();
}

// ----------------------------------------------------------------------------

bool RayTracingScene::ensureFrame(Frame& f) {
  auto grow = [](size_t needed, uint32_t current) {
    uint32_t capacity = std::max(current, 64u);
    while (capacity < needed) {
      capacity *= 2u;
    }
    return capacity;
  };
  auto destroy = [&](gpu::Buffer& b) {
    if (b.valid()) {
      context_ptr_->destroyBuffer(b);
    }
    b = {};
  };

  uint32_t const instance_capacity = grow(instances_.size(),  f.instance_capacity);
  uint32_t const geometry_capacity = grow(geometries_.size(), f.geometry_capacity);

  // -- Geometry table --
  if (geometry_capacity != f.geometry_capacity) {
    destroy(f.geometry_table);
    f.geometry_table = context_ptr_->createBuffer(
      "RayTracingScene::GeometryTable",
      geometry_capacity * sizeof(material_shader_interop::RTGeometryData),
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT
      | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
      VMA_MEMORY_USAGE_AUTO,
        VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT
      | VMA_ALLOCATION_CREATE_MAPPED_BIT
    );
    if (!f.geometry_table.valid()) {
      f.geometry_capacity = 0u;
      return false;
    }
    f.geometry_capacity = geometry_capacity;
    f.built_version = kNoVersion;
  }

  // -- Instances + TLAS storage + scratch --
  if (instance_capacity != f.instance_capacity) {
    accel::Destroy(*context_ptr_, f.tlas);
    destroy(f.tlas_scratch);
    destroy(f.instances);
    f.instance_capacity = 0u;

    f.instances = context_ptr_->createBuffer(
      "RayTracingScene::Instances",
      instance_capacity * sizeof(VkAccelerationStructureInstanceKHR),
        VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR
      | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
      VMA_MEMORY_USAGE_AUTO,
        VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT
      | VMA_ALLOCATION_CREATE_MAPPED_BIT
    );
    if (!f.instances.valid()) {
      return false;
    }

    // Size the TLAS for the capacity (the build range uses the actual count).
    VkAccelerationStructureGeometryKHR const geometry{
      .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
      .geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR,
      .geometry = {
        .instances = {
          .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR,
          .arrayOfPointers = VK_FALSE,
          .data = { .deviceAddress = f.instances.address },
        }
      },
    };
    VkAccelerationStructureBuildGeometryInfoKHR const sizing_info{
      .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR,
      .type  = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR,
      .flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR,
      .mode  = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR,
      .geometryCount = 1u,
      .pGeometries = &geometry,
    };
    VkAccelerationStructureBuildSizesInfoKHR sizes{
      .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR
    };
    vkGetAccelerationStructureBuildSizesKHR(
      context_ptr_->device(),
      VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
      &sizing_info,
      &instance_capacity,
      &sizes
    );

    f.tlas.build_sizes_info = sizes;
    f.tlas.buffer = context_ptr_->createBuffer(
      "RayTracingScene::TLAS",
      sizes.accelerationStructureSize,
        VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR
      | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
      VMA_MEMORY_USAGE_GPU_ONLY
    );
    f.tlas_scratch = context_ptr_->createBuffer(
      "RayTracingScene::TLAS::Scratch",
      sizes.buildScratchSize,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT
      | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
      VMA_MEMORY_USAGE_AUTO,
      VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT
    );
    if (!f.tlas.buffer.valid() || !f.tlas_scratch.valid()) {
      accel::Destroy(*context_ptr_, f.tlas);
      destroy(f.tlas_scratch);
      destroy(f.instances);
      return false;
    }

    VkAccelerationStructureCreateInfoKHR const create_info{
      .sType  = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR,
      .buffer = f.tlas.buffer.buffer,
      .size   = sizes.accelerationStructureSize,
      .type   = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR,
    };
    CHECK_VK(vkCreateAccelerationStructureKHR(
      context_ptr_->device(), &create_info, nullptr, &f.tlas.handle
    ));

    f.instance_capacity = instance_capacity;
    f.built_version = kNoVersion;
  }
  return true;
}

// ----------------------------------------------------------------------------

void RayTracingScene::recordDynamicBLAS(
  CommandEncoder const& cmd,
  Skinning const& skinning,
  Frame& f
) {
  auto const& vertex_buffer = pool_ptr_->vertex_buffer();
  auto const& index_buffer  = pool_ptr_->index_buffer();
  auto const& locations     = pool_ptr_->settings().attribute_locations;

  // (same condition as the raster path)
  bool const ready = skinning.ready();

  auto& dynamic = f.dynamic;

  // Reset state to know which one to destroy afterwards.
  for (auto& [_, s] : dynamic.blas) {
    s.used = false;
  }

  // -- 1. Restore the static data, find or create the BLAS of each dynamic instance --

  std::vector<std::pair<DynamicInstance const*, DynamicBLAS*>> work{};
  VkDeviceSize scratch_needed = 0u;

  for (auto const& si : dynamic_instances_) {
    auto const& mesh = *si.mesh;

    // Fallback state: shared bind pose BLAS and pool vertices.
    instances_[si.instance_index].accelerationStructureReference = mesh.blas.address;
    for (size_t i = 0; i < mesh.submeshes.size(); ++i) {
      geometries_[si.first_geometry + i].vertex_address =
        vertex_buffer.address + mesh.submeshes[i].draw_descriptor.vertexOffset
      ;
    }
    if (!ready) {
      continue;
    }

    // When the mesh has changed (eg. new entity)
    auto& s = dynamic.blas[si.entity];
    if (s.mesh != si.mesh) {
      accel::Destroy(*context_ptr_, s.blas);
      s = {};
      if (!accel::CreateDynamicBLAS(
            *context_ptr_, *si.asset, mesh,
            vertex_buffer, index_buffer, locations, s.blas
      )) {
        dynamic.blas.erase(si.entity);
        continue;
      }
      s.mesh = si.mesh;
    }
    s.used = true;
    scratch_needed = std::max(scratch_needed, s.blas.scratch_size);
    work.emplace_back(&si, &s);
  }

  // Free the BLAS of gone entities since this slot's last use.
  std::erase_if(dynamic.blas, [&](auto& kv) {
    if (kv.second.used) {
      return false;
    }
    accel::Destroy(*context_ptr_, kv.second.blas);
    return true;
  });

  if (work.empty()) {
    return;
  }

  // -- 2. Scratch, shared by all the builds --

  if (scratch_needed > dynamic.scratch_size) {
    if (dynamic.scratch.valid()) {
      context_ptr_->destroyBuffer(dynamic.scratch);
    }
    dynamic.scratch = context_ptr_->createBuffer(
      "RayTracingScene::DynamicBLAS::Scratch",
      scratch_needed,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT
      | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
      VMA_MEMORY_USAGE_AUTO,
      VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT
    );
    dynamic.scratch_size = dynamic.scratch.valid() ? scratch_needed : 0u;
    if (!dynamic.scratch.valid()) {
      LOGE("RayTracingScene: failed to allocate the dynamic BLAS scratch buffer.");
      return; // (instances stay on the bind pose BLAS)
    }
  }

  // -- 3. Build or refit each BLAS from this frame's skinned vertices, then patch --

  std::vector<VkDeviceAddress> addresses{};

  for (auto const& [si, s] : work) {
    auto const& mesh = *si->mesh;

    // Same traversal order as Skinning::build / SceneRenderer::buildDrawLists.
    addresses.resize(mesh.submeshes.size());
    uint32_t job = si->first_job;
    for (size_t i = 0; i < mesh.submeshes.size(); ++i) {
      auto const& submesh = mesh.submeshes[i];
      if (submesh.has_skinned_output()) {
        addresses[i] = skinning.address() + skinning.output_offset(job++);
      } else {
        addresses[i] = vertex_buffer.address + submesh.draw_descriptor.vertexOffset;
      }
    }

    bool const refit = s->built && (s->since_rebuild < kSkinnedBLASRebuildPeriod);

    if (!accel::BuildDynamicBLAS(
          cmd.handle(), *si->asset, mesh, vertex_buffer, index_buffer, locations,
          addresses, dynamic.scratch.address, s->blas, refit
    )) {
      s->built = false;
      continue; // (fallback to bind pose)
    }
    s->built = true;
    s->since_rebuild = refit ? (s->since_rebuild + 1u) : 0u;

    // The TLAS instance uses this BLAS, hit shaders read the skinned vertices.
    instances_[si->instance_index].accelerationStructureReference = s->blas.address;
    for (size_t i = 0; i < addresses.size(); ++i) {
      geometries_[si->first_geometry + i].vertex_address = addresses[i];
    }
  }
}

/* -------------------------------------------------------------------------- */