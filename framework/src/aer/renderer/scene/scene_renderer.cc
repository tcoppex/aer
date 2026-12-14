#include "aer/renderer/scene/scene_renderer.h"

#include <cstring>
#include <algorithm>

#include "aer/core/camera/camera.h"
#include "aer/gpu/command_encoder.h"
#include "aer/renderer/render_context.h"
#include "aer/renderer/renderer_flags.h"

#include "aer/world/animation/system/animation_components.h" //

/* -------------------------------------------------------------------------- */

static_assert(
  (offsetof(material_shader_interop::FrameData, lighting_address) % 8u) == 0u,
  "FrameData::lighting_address must be 8-bytes aligned."
);

/* -------------------------------------------------------------------------- */

SceneRenderer::SceneRenderer() = default;
SceneRenderer::~SceneRenderer() = default;

// ----------------------------------------------------------------------------

bool SceneRenderer::setup(
  RenderContext const& ctx,
  GpuPool& gpu_pool,
  MaterialFxRegistry& material_fx_registry,
  uint32_t frames_in_flight
) {
  LOG_CHECK(frames_in_flight > 0u);

  context_ptr_      = &ctx;
  pool_ptr_         = &gpu_pool;
  frames_in_flight_ = frames_in_flight;

  /* Create the Frame SBO fixed ring. */
  {
    auto const& props = context_ptr_->gpu_properties();

    frame_data_stride_ = utils::AlignTo(
      sizeof(material_shader_interop::FrameData),
      props.limits.minUniformBufferOffsetAlignment
    );

    frame_sbo_ = context_ptr_->createBuffer(
      frame_data_stride_ * frames_in_flight_,
      VK_BUFFER_USAGE_STORAGE_BUFFER_BIT
    | VK_BUFFER_USAGE_TRANSFER_DST_BIT
    | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT
      ,
      VMA_MEMORY_USAGE_AUTO,
      VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT
    | VMA_ALLOCATION_CREATE_MAPPED_BIT
    );
  }
  if (!frame_sbo_.valid()) {
    LOGE("SceneRenderer: failed to allocated the frame ring buffer.");
    return false;
  }

  if (!skinning_.setup(ctx, gpu_pool, frames_in_flight)) {
    return false;
  }
  ray_tracing_.setup(ctx, gpu_pool, frames_in_flight);

  if (!light_manager_.setup(ctx, frames_in_flight)) {
    return false;
  }

  // Transforms SBO (growable)
  return growTransforms(kInitialRenderableCapacity);
}

// ----------------------------------------------------------------------------

void SceneRenderer::release() {
  if (context_ptr_ == nullptr) {
    return;
  }

  light_manager_.release();
  ray_tracing_.release();
  skinning_.release();

  context_ptr_->destroyBuffer(frame_sbo_);
  context_ptr_->destroyBuffer(transforms_sbo_);
  retired_.release(*context_ptr_);

  *this = {};
}

// ----------------------------------------------------------------------------

void SceneRenderer::update(
  ecs::Hierarchy& scene,
  Camera const& camera,
  float elapsed_time,
  RendererFlags flags
) {
  LOG_CHECK(frame_sbo_.valid());
  LOG_CHECK(transforms_sbo_.valid());

  pool_generation_ = pool_ptr_->generation();

  skinning_.build(scene, raster_enabled_ || ray_tracing_.enabled());
  buildDrawLists(scene, camera);
  light_manager_.update(scene);
  buildFrameData(camera, elapsed_time, flags);

  ray_tracing_.collect(scene, skinning_);

  pending_upload_ = true;
}

// ----------------------------------------------------------------------------

void SceneRenderer::upload(uint32_t frame_index) {
  LOG_CHECK(frame_index < frames_in_flight_);
  ring_slot_ = frame_index;

  if (!pending_upload_) {
    return;
  }
  pending_upload_ = false;
  retired_.collect(*context_ptr_, frame_counter_);

  if ((transforms_staging_.size() > transforms_capacity_)
   && !growTransforms(static_cast<uint32_t>(transforms_staging_.size()))) {
    for (auto& lookup : lookups_) {
      lookup.clear();
    }
    return;
  }

  light_manager_.upload(frame_index);
  writeFrameData();
  uploadTransforms();
  skinning_.upload(ring_slot_, frame_counter_);

  ++frame_counter_;
}

// ----------------------------------------------------------------------------

void SceneRenderer::render(RenderPassEncoder const& pass) {
  if (!pool_ptr_ || frame_data_current_address_ == 0u || poolChanged()) {
    return;
  }
  auto const& vertex_buffer = pool_ptr_->vertex_buffer();
  auto const& index_buffer  = pool_ptr_->index_buffer();

  // Skinned submeshes read the current slice of the skinned buffer.
  bool const skin_ready = skinning_.ready();
  VkDeviceSize const skinned_slice = skinning_.slice_offset();
  uint32_t instance_index = 0u;

  for (auto& lookup : lookups_) {
    for (auto& [key, items] : lookup) {
      if (items.empty()) {
        continue;
      }
      auto const [fx, states] = key;

      fx->prepareDrawState(pass, states);
      auto const material_buffer_address = fx->material_buffer_address();

      for (auto const& item : items) {
        auto const& mat = item.material;
        fx->set_push_constant_generic({
          .frame_buffer_address     = frame_data_current_address_,
          .transform_buffer_address = transforms_current_address_,
          .material_buffer_address  = material_buffer_address,
          // .flags                    = item.draw_flags,
          .dissolve                 = item.dissolve,
          .transform_index          = item.transform_slot,
          .material_index           = mat->material_index,
          .instance_index           = instance_index++,
        });
        fx->pushConstant(pass);

        pass.setPrimitiveTopology(item.mesh->topology);
        pass.setCullMode(mat->double_sided ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT);

        auto const& desc = item.submesh->draw_descriptor;
        if (skin_ready && item.skinned_offset != kInvalidIndexU64) [[unlikely]] {
          auto vertex_base = skinned_slice + item.skinned_offset;
          pass.bindAndDraw(
            desc, skinning_.buffer(), index_buffer, vertex_base, desc.instanceCount
          );
        } else {
          pass.bindAndDraw(desc, vertex_buffer, index_buffer);
        }
      }
    }
  }
}

/* -------------------------------------------------------------------------- */

bool SceneRenderer::growTransforms(uint32_t min_count) {
  uint32_t capacity = std::max(transforms_capacity_, kInitialRenderableCapacity);
  while (capacity < min_count) {
    capacity *= 2u;
  }
  if (capacity == transforms_capacity_) {
    return true;
  }

  VkDeviceSize const slice_stride = utils::AlignTo(
    static_cast<VkDeviceSize>(capacity) * sizeof(mat4),
    kSliceAlignment
  );

  auto new_sbo = context_ptr_->createBuffer(
    slice_stride * frames_in_flight_,
      VK_BUFFER_USAGE_STORAGE_BUFFER_BIT
    | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT
    ,
    VMA_MEMORY_USAGE_AUTO,
      VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT
    | VMA_ALLOCATION_CREATE_MAPPED_BIT
  );

  if (!new_sbo.valid()) {
    LOGE("SceneRenderer: failed to grow the transforms buffer ({} matrices).", capacity);
    return false;
  }

  if (transforms_sbo_.valid()) {
    // (safe to free after frames_in_flight_ frame)
    retired_.retire(transforms_sbo_, frame_counter_ + frames_in_flight_);
  }

  transforms_sbo_           = new_sbo;
  transforms_capacity_      = capacity;
  transforms_slice_stride_  = slice_stride;
  transforms_staging_.reserve(capacity);

  return true;
}

// ----------------------------------------------------------------------------

void SceneRenderer::uploadTransforms() {
  if (transforms_staging_.empty()) {
    return;
  }
  LOG_CHECK(transforms_staging_.size() <= transforms_capacity_);

  // uint32_t const slot = static_cast<uint32_t>(frame_counter_ % frames_in_flight_);
  // VkDeviceSize const offset = slot * transforms_slice_stride_;

  // (we do not use internal 'frame_counter_' in case the renderer kept the same frame).
  VkDeviceSize const offset = static_cast<VkDeviceSize>(ring_slot_) * transforms_slice_stride_;

  context_ptr_->writeBuffer(
    transforms_sbo_,
    offset,
    transforms_staging_.data(),
    0u,
    transforms_staging_.size() * sizeof(mat4)
  );

  transforms_current_address_ = transforms_sbo_.address + offset;
}

// ----------------------------------------------------------------------------

void SceneRenderer::computeSkinning(CommandEncoder const& cmd) {
  if (poolChanged()) {
    return;
  }
  skinning_.compute(cmd, ray_tracing_.enabled());
}

// ----------------------------------------------------------------------------

void SceneRenderer::buildDrawLists(ecs::Hierarchy& scene, Camera const& camera) {
  for (auto& lookup : lookups_) {
    lookup.clear();
  }
  transforms_staging_.clear();

  if (!raster_enabled_) {
    return;
  }

  vec3 const camera_pos = camera.position();
  vec3 const camera_dir = camera.direction();

  // -- Retrieve submeshes associated to each MaterialFx --
  using namespace ecs::component;
  bool const has_dissolve = scene.hasComponent<Dissolve>();

  scene.each<GlobalTransform, Renderable>(
    [&](entt::entity entity, GlobalTransform const& global, Renderable const& renderable) {
      // Resolve the asset, skip stale handles.
      auto const* da = pool_ptr_->find(renderable.asset);
      if (!da || renderable.mesh_index >= da->meshes.size()) {
        return;
      }
      auto const& mesh = da->meshes[renderable.mesh_index];

      uint32_t const slot = static_cast<uint32_t>(transforms_staging_.size());
      transforms_staging_.push_back(global.worldMatrix);

      vec3 const pos = lina::to_vec3(global.worldMatrix.w);
      float const sort_key = lina::dot(camera_dir, camera_pos - pos);

      float dissolve = 0.0f;
      if (has_dissolve) {
        if (auto const* d = scene.findComponent<Dissolve>(entity)) {
          dissolve = d->amount;
        }
      }

      // Skinned submeshes of this entity map to consecutive jobs.
      uint32_t next_job = skinning_.first_job(entity);

      for (auto const& submesh : mesh.submeshes) {
        uint64_t skinned_offset = kInvalidIndexU64;
        if ((next_job != Skinning::kNoJob)
         && submesh.has_skinned_output()
        ) {
          skinned_offset = skinning_.output_offset(next_job++);
        }
        if (submesh.asset_material_index >= da->materials.size()) {
          continue;
        }
        auto const& material = da->materials[submesh.asset_material_index];
        if (!material.fx) {
          continue;
        }
        lookups_[material.states.alpha_mode]
                [FxHashPair{material.fx, material.states}]
          .push_back({
            .submesh        = &submesh,
            .material       = &material,
            .mesh           = &mesh,
            .transform_slot = slot,
            .skinned_offset = skinned_offset,
            .sort_key       = sort_key,
            .dissolve       = dissolve,
          });
      }
    }
  );

  // -- Sort each buffer of submeshes --

  // Stable sort keeps the submesh order of a same renderable (identical keys).
  auto sort_buckets = [](auto& lookup, auto comp) {
    for (auto& [_, items] : lookup) {
      std::ranges::stable_sort(items, comp, &DrawItem::sort_key);
    }
  };

  sort_buckets(lookups_[AlphaMode::Opaque], std::less{});     // front to back (early-z)
  // sort_buckets(lookups_[AlphaMode::Mask],   std::less{});     // mask stays unsorted
  sort_buckets(lookups_[AlphaMode::Blend],  std::greater{});  // back to front
}

// ----------------------------------------------------------------------------

void SceneRenderer::buildFrameData(
  Camera const& camera,
  float elapsed_time,
  RendererFlags renderer_flags
) {
  // Current surface size, provided by the Renderer to the RenderContext.
  auto const& surface_size = context_ptr_->default_surface_size(); //

  frame_data_ = material_shader_interop::FrameData{
    .default_world_matrix = context_ptr_->default_world_matrix(),
    .cameraPos_Time       = vec4(camera.position(), elapsed_time),
    .resolution           = vec2(surface_size.width, surface_size.height),
    .frame                = static_cast<uint32_t>(frame_counter_),
    .renderer_states      = underlying_cast(renderer_flags),
    .exposure             = exposure_,
    .tonemapping          = tonemapping_,
    // .lighting_address     = light_manager_.address(), // (not available yet)
    .near_fade_min        = near_fade_.x,
    .near_fade_max        = near_fade_.y,
  };

  /* Copy the multiview camera transforms (bounded by the destination size). */
  {
    static_assert(std::is_trivially_copyable_v<Camera::Matrices>);
    static_assert(sizeof(material_shader_interop::CameraData) == sizeof(Camera::Matrices));
    auto const& src = camera.matrices_array();
    auto& dst = frame_data_.cameras;
    size_t const count = std::min<size_t>(src.size(), std::size(dst));
    std::memcpy(dst, (void const*)src.data(), sizeof(Camera::Matrices) * count);
  }
}

// ----------------------------------------------------------------------------

void SceneRenderer::writeFrameData() {
  // The address might just have changed, so we update it here.
  frame_data_.lighting_address = light_manager_.address();

  VkDeviceSize const offset = VkDeviceSize(ring_slot_) * frame_data_stride_;
  context_ptr_->writeBuffer(frame_sbo_, offset, &frame_data_, 0u, sizeof(frame_data_));
  frame_data_current_address_ = frame_sbo_.address + offset;
}

// ----------------------------------------------------------------------------

void SceneRenderer::recordAccelerationStructures(CommandEncoder const& cmd) {
  if (poolChanged()) {
    return;
  }
  ray_tracing_.record(cmd, skinning_, ring_slot_);
}

// ----------------------------------------------------------------------------

RayTracingView SceneRenderer::ray_tracing_view() const {
  return ray_tracing_.view(ring_slot_, frame_data_current_address_);
}

/* -------------------------------------------------------------------------- */