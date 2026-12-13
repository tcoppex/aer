#ifndef AER_RENDERER_SCENE_SCENE_RENDERER_H_
#define AER_RENDERER_SCENE_SCENE_RENDERER_H_

#include <map>
#include <utility>
#include <unordered_map>
#include <vector>

#include "aer/core/common.h"
#include "aer/core/enum_array.h"
#include "aer/gpu/types.h"
#include "aer/world/ecs/hierarchy.h"

#include "aer/renderer/scene/skinning.h"
#include "aer/renderer/scene/rt/ray_tracing_scene.h"
#include "aer/renderer/scene/rt/ray_tracing_view.h"
#include "aer/renderer/lighting/light_manager.h"
#include "aer/renderer/resources/gpu_pool.h"
#include "aer/renderer/resources/retired_buffers.h"
#include "aer/renderer/materials/material_fx_registry.h"

#include "aer/shaders/vertex_layout.h" //

class Camera;
class RenderContext;
class CommandEncoder;
class RenderPassEncoder;

enum class RendererFlags : uint32_t;

/* -------------------------------------------------------------------------- */

///
/// Per-frame drawing
/// owns what depends on scene content (draw lists, transforms, frame data)
/// allocated as ring buffers, and drives the Skinning & RayTracingScene passes.
///
class SceneRenderer {
 private:
  static constexpr uint32_t kInitialRenderableCapacity = 1024u;
  static constexpr VkDeviceSize kSliceAlignment = 256u;

 private:
  struct DrawItem {
    DeviceSubmesh const*  submesh{};
    DeviceMaterial const* material{};
    DeviceMesh const*     mesh{};
    uint32_t              transform_slot{};
    uint64_t              skinned_offset{kInvalidIndexU64};
    float                 sort_key{};
    float                 dissolve{};
  };

  using FxHashPair        = std::pair<MaterialFx*, assets::MaterialStates>;
  using DrawItems         = std::vector<DrawItem>;
  using FxDrawablesLookup = std::map<FxHashPair, DrawItems>;
  using AlphaMode         = assets::MaterialStates::AlphaMode;

 public:
  SceneRenderer();
  ~SceneRenderer();

  bool setup(RenderContext const&, GpuPool&, MaterialFxRegistry&, uint32_t frames_in_flight);

  void release();

  void update(
    ecs::Hierarchy&,
    Camera const&,
    float elapsed_time,
    RendererFlags renderer_flags
  );

  /* Display transform applied at the end of the lit materials :
   * linear exposure scale (2^EV) and tonemapping operator (Tonemapping value). */
  void set_display(float exposure, uint32_t tonemapping) noexcept {
    exposure_ = exposure;
    tonemapping_ = tonemapping;
  }

  /* Screen-door fade of the lit materials close to the camera :
   * fully hidden under `hidden`, fully visible above `visible` (disabled if visible <= 0). */
  void set_near_fade(float hidden, float visible) noexcept {
    near_fade_ = vec2(hidden, visible);
  }

  void upload(uint32_t frame_index);

  void computeSkinning(CommandEncoder const&);

  void render(RenderPassEncoder const&);

  // void onFramesInFlightChanged(uint32_t frames_in_fligh);

  /* Lighting (scene lights and technique). */
  LightManager& light_manager() noexcept { return light_manager_; }

 private:
  bool growTransforms(uint32_t min_count);

  void uploadTransforms();

  void collectRetired();

  void buildDrawLists(ecs::Hierarchy&, Camera const&);

  void buildFrameData(Camera const& camera, float elapsed_time, RendererFlags renderer_flags);

  void writeFrameData();

  [[nodiscard]]
  bool poolChanged() const noexcept {
    return pool_ptr_ && (pool_ptr_->generation() != pool_generation_);
  }

 private:
  RenderContext const* context_ptr_{};

  GpuPool* pool_ptr_{};
  uint32_t pool_generation_{};

  bool pending_upload_{};
  uint32_t ring_slot_{}; //

  uint32_t frames_in_flight_{};
  uint64_t frame_counter_{}; //

  gpu::Buffer       frame_sbo_{};
  VkDeviceSize      frame_data_stride_{};
  VkDeviceAddress   frame_data_current_address_{};
  material_shader_interop::FrameData frame_data_{}; //

  // -- Transforms --
  gpu::Buffer       transforms_sbo_{};
  uint32_t          transforms_capacity_{};
  VkDeviceSize      transforms_slice_stride_{};
  VkDeviceAddress   transforms_current_address_{};
  std::vector<mat4> transforms_staging_{};

  // -- Skinning --
  RetiredBuffers    retired_{};
  Skinning          skinning_{};

  // -- Lighting --
  LightManager      light_manager_{};

  // -- Draw sort --
  EnumArray<FxDrawablesLookup, AlphaMode> lookups_{};

  // ------------------------
  float    exposure_{1.0f};
  uint32_t tonemapping_{};
  vec2     near_fade_{0.0f, 0.0f};
  // ------------------------

  // -- Ray tracing --
 public:
  /* When false skip building the raster draw lists (eg. for ray traced only frame). */
  void set_rasterization_enabled(bool enabled) noexcept {
    raster_enabled_ = enabled;
  }

  /* When false skip building TLAS data. */
  void set_ray_tracing_enabled(bool enabled) {
    ray_tracing_.set_enabled(enabled);
  }

  void recordAccelerationStructures(CommandEncoder const& cmd);

  /* Current frame's ray tracing data.
   * Invalid when RT is disabled, nothing is traceable, or recordAccelerationStructures()
   * was not called this frame. */
  [[nodiscard]]
  RayTracingView ray_tracing_view() const;

 private:
  bool raster_enabled_{true}; //
  RayTracingScene ray_tracing_{};
};

/* -------------------------------------------------------------------------- */

#endif // AER_RENDERER_SCENE_SCENE_RENDERER_H_