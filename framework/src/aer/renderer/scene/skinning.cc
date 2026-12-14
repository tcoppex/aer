#include "aer/renderer/scene/skinning.h"

#include <algorithm>
#include <cstring>

#include "aer/gpu/command_encoder.h"
#include "aer/renderer/render_context.h"
#include "aer/world/animation/system/animation_components.h" // Skin, MorphWeights

#include "aer/shaders/vertex_layout.h"
#include "aer/shaders/skinning_layout.h"

/* -------------------------------------------------------------------------- */

bool Skinning::setup(
  RenderContext const& ctx,
  GpuPool& pool,
  uint32_t frames_in_flight
) {
  context_ptr_ = &ctx;
  pool_ptr_ = &pool;
  frames_in_flight_ = frames_in_flight;

  layout_ = context_ptr_->createPipelineLayout({
    .pushConstantRanges = {
      {
        .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
        .size = sizeof(skinning_shader_interop::SkinningPushConstant),
      }
    }
  });
  if (layout_ == VK_NULL_HANDLE) {
    return false;
  }

  auto const shader = context_ptr_->createShaderModule(
    FRAMEWORK_COMPILED_SHADERS_DIR "skinning/", "skin_vertices.slang"
  );
  pipeline_ = context_ptr_->createComputePipeline(layout_, shader);
  context_ptr_->releaseShaderModule(shader);

  return true;
}

// ----------------------------------------------------------------------------

void Skinning::release() {
  if (context_ptr_ == nullptr) {
    return;
  }

  if (layout_ != VK_NULL_HANDLE) {
    context_ptr_->destroyPipeline(pipeline_);
    context_ptr_->destroyPipelineLayout(layout_);
  }
  context_ptr_->destroyBuffer(palette_.buffer);
  context_ptr_->destroyBuffer(skinned_.buffer);
  retired_.release(*context_ptr_);

  *this = {};
}

// ----------------------------------------------------------------------------

void Skinning::build(ecs::Hierarchy& scene, bool enabled) {
  jobs_.clear();
  first_job_.clear();
  palette_staging_.clear();
  skinned_bytes_ = 0u;

  if (!enabled) {
    return;
  }

  using namespace ecs::component;

  // static_assert(
  //   static_cast<uint32_t>(SkinningMode::Linear) == skinning_shader_interop::kSkinningModeLinear
  //   && static_cast<uint32_t>(SkinningMode::DualQuaternion) == skinning_shader_interop::kSkinningModeDualQuaternion,
  //   "SkinningMode must match the shader interop constants."
  // );

  auto& reg = scene.registry;

  scene.each<Renderable>(
    [&](entt::entity entity, Renderable const& renderable) {
      auto const* skin  = reg.try_get<Skin>(entity);
      auto const* morph = reg.try_get<MorphWeights>(entity);
      bool const use_skin  = skin  && !skin->matrices.empty();
      bool const use_morph = morph && !morph->weights.empty();
      if (!use_skin && !use_morph) {
        return;
      }

      // retrieve the device asset associated with the mesh.
      auto const* da = pool_ptr_->find(renderable.asset);
      if (!da || renderable.mesh_index >= da->meshes.size()) {
        return;
      }
      if (use_skin && skin->matrices.size() > kJointsWarnThreshold) {
        HLOGW("Skinning: a skin has {} joints (> {}).", skin->matrices.size(), kJointsWarnThreshold);
      }
      auto const& mesh = da->meshes[renderable.mesh_index];

      // Shared by the submeshes of the entity, in mat4 slots of palette_staging_.
      uint32_t palette_offset = kInvalidIndexU32;
      uint32_t weights_offset = kInvalidIndexU32;

      for (auto const& submesh : mesh.submeshes) {
        if (!submesh.has_skinned_output()) {
          continue;
        }
        auto const& desc = submesh.draw_descriptor;

        bool const skin_on  = use_skin  && submesh.has_skin();
        bool const morph_on = use_morph && submesh.has_morph();

        if (skin_on && palette_offset == kInvalidIndexU32) {
          palette_offset = static_cast<uint32_t>(palette_staging_.size());
          palette_staging_.insert(
            palette_staging_.end(), skin->matrices.begin(), skin->matrices.end()
          );
        }
        if (morph_on && weights_offset == kInvalidIndexU32) {
          weights_offset = static_cast<uint32_t>(palette_staging_.size());
          size_t const slots = (morph->weights.size() + 15u) / 16u;  // 16 floats per mat4
          palette_staging_.resize(palette_staging_.size() + slots, mat4{});
          std::memcpy(
            reinterpret_cast<float*>(palette_staging_.data() + weights_offset), //
            morph->weights.data(),
            morph->weights.size() * sizeof(float)
          );
        }

        first_job_.try_emplace(entity, static_cast<uint32_t>(jobs_.size()));

        skinned_bytes_ = utils::AlignTo(skinned_bytes_, kSkinnedAlignment);
        jobs_.push_back({
          .vertex_offset  = desc.vertexOffset,
          .skin_offset    = skin_on  ? submesh.skin_vertex_offset : kInvalidIndexU64,
          .morph_offset   = morph_on ? submesh.morph_offset       : kInvalidIndexU64,
          .out_offset     = skinned_bytes_,
          .palette_offset = skin_on  ? palette_offset : 0u,
          .weights_offset = morph_on ? weights_offset : 0u,
          .joint_count    = skin_on  ? static_cast<uint32_t>(skin->matrices.size()) : 0u,
          .vertex_count   = desc.vertexCount,
          .morph_count    = morph_on
            ? std::min(submesh.morph_count, static_cast<uint32_t>(morph->weights.size()))
            : 0u,
          .mode           = skin_on
            ? static_cast<uint32_t>(skin->palette_mode)
            : skinning_shader_interop::kSkinningModeNone,
        });
        skinned_bytes_ += static_cast<uint64_t>(desc.vertexCount)
                        * sizeof(material_shader_interop::Vertex);
      }
    }
  );

  // A job may use neither palette nor weights, keep the buffer valid anyway.
  if (!jobs_.empty() && palette_staging_.empty()) {
    palette_staging_.push_back(mat4{lina::identity});
  }
}

// ----------------------------------------------------------------------------

void Skinning::upload(uint32_t ring_slot, uint64_t frame_counter) {
  ring_slot_ = ring_slot;
  frame_counter_ = frame_counter;
  retired_.collect(*context_ptr_, frame_counter_);

  pending_ = false;
  palette_.current_address = 0u;
  skinned_.current_address = 0u;

  if (jobs_.empty()) {
    return;
  }

  VkBufferUsageFlags2KHR skinned_usage =
      VK_BUFFER_USAGE_STORAGE_BUFFER_BIT
    | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT
    | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT
    ;

  if (pool_ptr_->settings().ray_tracing) {
    skinned_usage |= VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
  }

  auto const palette_bytesize = palette_staging_.size() * sizeof(palette_staging_[0]);

  bool const ok = ensureSliceBuffer(
    palette_,
    palette_bytesize,
      VK_BUFFER_USAGE_STORAGE_BUFFER_BIT
    | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
    VMA_MEMORY_USAGE_AUTO,
      VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT
    | VMA_ALLOCATION_CREATE_MAPPED_BIT
  ) && ensureSliceBuffer(
    skinned_,
    skinned_bytes_,
    skinned_usage,
    VMA_MEMORY_USAGE_GPU_ONLY,
    {}
  );

  if (!ok) {
    jobs_.clear();
    return;
  }

  VkDeviceSize const palette_offset = VkDeviceSize(ring_slot_) * palette_.stride;
  VkDeviceSize const skinned_offset = VkDeviceSize(ring_slot_) * skinned_.stride;

  context_ptr_->writeBuffer(
    palette_.buffer,
    palette_offset,
    palette_staging_.data(),
    0u,
    palette_bytesize
  );
  palette_.current_address = palette_.buffer.address + palette_offset;
  skinned_.current_address = skinned_.buffer.address + skinned_offset;

  pending_ = (layout_ != VK_NULL_HANDLE);
}

// ----------------------------------------------------------------------------

void Skinning::compute(CommandEncoder const& cmd, bool ray_tracing) {
  if (!pending_ || jobs_.empty()) {
    return;
  }
  pending_ = false;

  LOG_CHECK(palette_.current_address != 0u && skinned_.current_address != 0u);

  auto const vertex_base = pool_ptr_->vertex_buffer().address;
  cmd.bindPipeline(pipeline_);

  for (auto const& job : jobs_) {
    constexpr uint64_t kSlotBytes = sizeof(decltype(palette_staging_)::value_type);
    auto const pc = skinning_shader_interop::SkinningPushConstant{
      .src_vertices  = vertex_base + job.vertex_offset,
      .skin_vertices = (job.skin_offset != kInvalidIndexU64) ? vertex_base + job.skin_offset : 0u,
      .dst_vertices  = skinned_.current_address + job.out_offset,
      .palette       = palette_.current_address + job.palette_offset * kSlotBytes,
      .morph_deltas  = (job.morph_offset != kInvalidIndexU64) ? vertex_base + job.morph_offset : 0u,
      .morph_weights = palette_.current_address + job.weights_offset * kSlotBytes,
      .vertex_count  = job.vertex_count,
      .joint_count   = job.joint_count,
      .mode          = job.mode,
      .morph_count   = job.morph_count,
    };
    cmd.pushConstant(pc, VK_SHADER_STAGE_COMPUTE_BIT);
    cmd.runKernel<skinning_shader_interop::kSkinningGroupSize>(job.vertex_count);
  }

  VkPipelineStageFlags2 dst_stages  = VK_PIPELINE_STAGE_2_VERTEX_ATTRIBUTE_INPUT_BIT;
  VkAccessFlags2        dst_access  = VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT;
  if (ray_tracing) {
    dst_stages |= VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR
               |  VK_PIPELINE_STAGE_2_RAY_TRACING_SHADER_BIT_KHR
               |  VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT
               |  VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    dst_access |= VK_ACCESS_2_SHADER_READ_BIT;
  }

  cmd.pipelineBufferBarriers({{
    .srcStageMask  = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
    .srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
    .dstStageMask  = dst_stages,
    .dstAccessMask = dst_access,
    .buffer = skinned_.buffer.buffer,
    .offset = slice_offset(),
    .size   = skinned_bytes_,
  }});
}

// ----------------------------------------------------------------------------

uint32_t Skinning::first_job(entt::entity entity) const {
  auto const it = first_job_.find(entity);
  return (it != first_job_.end()) ? it->second : kNoJob;
}

uint64_t Skinning::output_offset(uint32_t job) const {
  LOG_CHECK(job < jobs_.size());
  return jobs_[job].out_offset;
}

// ----------------------------------------------------------------------------

bool Skinning::ensureSliceBuffer(
  SliceBuffer& slices,
  VkDeviceSize min_slice_bytes,
  VkBufferUsageFlags2KHR usage,
  VmaMemoryUsage memory_usage,
  VmaAllocationCreateFlags flags
) {
  if (min_slice_bytes <= slices.stride) {
    return true;
  }

  VkDeviceSize stride = std::max<VkDeviceSize>(slices.stride, kSliceAlignment);
  while (stride < min_slice_bytes) {
    stride *= 2u;
  }

  auto buffer = context_ptr_->createBuffer(
    stride * frames_in_flight_, usage, memory_usage, flags
  );
  if (!buffer.valid()) {
    LOGE("Skinning: failed to create a skinning buffer.");
    return false;
  }

  // Contents are rewritten every frame, the old buffer only needs to outlive
  // the frames in flight.
  if (slices.buffer.valid()) {
    retired_.retire(slices.buffer, frame_counter_ + frames_in_flight_);
  }
  slices.buffer = buffer;
  slices.stride = stride;
  return true;
}

/* -------------------------------------------------------------------------- */