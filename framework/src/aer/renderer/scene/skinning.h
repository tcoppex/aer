#ifndef AER_RENDERER_SCENE_SKINNING_H_
#define AER_RENDERER_SCENE_SKINNING_H_

#include <unordered_map>
#include <vector>

#include "aer/core/common.h"
#include "aer/gpu/types.h"
#include "aer/world/ecs/hierarchy.h"
#include "aer/renderer/pipeline.h"
#include "aer/renderer/resources/gpu_pool.h"
#include "aer/renderer/resources/retired_buffers.h"

class CommandEncoder;
class RenderContext;

/* -------------------------------------------------------------------------- */

///
/// GPU skinning & morphing of the scene's deformable meshes.
///
/// Each frame :
///   - build() collects one job per deformable submesh,
///   - upload() writes the matrix palette / morph weights to the ring slot,
///   - compute() runs the jobs into the `skinned` buffer, which draw lists
///      and dynamic BLAS then read.
///
/// Jobs of an entity are consecutive and follow its submesh order.
///
class Skinning {
 public:
  static constexpr uint32_t kNoJob = kInvalidIndexU32;

 private:
  static constexpr uint32_t     kJointsWarnThreshold = 256u;
  static constexpr VkDeviceSize kSliceAlignment      = 256u;
  static constexpr VkDeviceSize kSkinnedAlignment    = 16u;

  struct Job {
    uint64_t vertex_offset{};
    uint64_t skin_offset{kInvalidIndexU64};
    uint64_t morph_offset{kInvalidIndexU64};
    uint64_t out_offset{};

    uint32_t palette_offset{};    // in mat4 slots of palette_staging_
    uint32_t weights_offset{};    // idem
    uint32_t joint_count{};
    uint32_t vertex_count{};
    uint32_t morph_count{};
    uint32_t mode{};
  };

  struct SliceBuffer {
    gpu::Buffer buffer{};
    VkDeviceSize    stride{};
    VkDeviceAddress current_address{};
  };

 public:
  bool setup(RenderContext const&, GpuPool&, uint32_t frames_in_flight);

  void release();

  /* Collect the jobs of the frame.
   * When `enabled` is false, nothing consumes the result. */
  void build(ecs::Hierarchy&, bool enabled);

  /* Send the data to the device and update the result getters. */
  void upload(uint32_t ring_slot, uint64_t frame_counter);

  /* When `ray_tracing` is true the barrier extends to their resources. */
  void compute(CommandEncoder const&, bool ray_tracing);

  // -- Results getters, valid for the current frame once upload() has run --

  [[nodiscard]]
  bool ready() const noexcept {
    return skinned_.current_address != 0u;
  }

  /* First job of an entity, `kNoJob` if it has none. */
  [[nodiscard]]
  uint32_t first_job(entt::entity) const;

  [[nodiscard]]
  uint64_t output_offset(uint32_t job) const;

  [[nodiscard]]
  gpu::Buffer const& buffer() const noexcept {
    return skinned_.buffer;
  }

  [[nodiscard]]
  VkDeviceSize slice_offset() const noexcept {
    return static_cast<VkDeviceSize>(ring_slot_) * skinned_.stride;
  }

  [[nodiscard]]
  VkDeviceAddress address() const noexcept {
    return skinned_.current_address;
  }

 private:
  bool ensureSliceBuffer(
    SliceBuffer&,
    VkDeviceSize min_slice_bytes,
    VkBufferUsageFlags2KHR usage,
    VmaMemoryUsage memory_usage,
    VmaAllocationCreateFlags flags
  );

 private:
  RenderContext const* context_ptr_{};
  GpuPool* pool_ptr_{};

  uint32_t frames_in_flight_{};
  uint32_t ring_slot_{};
  uint64_t frame_counter_{};

  std::vector<Job>   jobs_{};
  std::vector<mat4>  palette_staging_{};
  uint64_t           skinned_bytes_{};
  SliceBuffer        palette_{};
  SliceBuffer        skinned_{};
  VkPipelineLayout   layout_{};
  Pipeline           pipeline_{};
  bool               pending_{};

  std::unordered_map<entt::entity, uint32_t> first_job_{};

  RetiredBuffers retired_{};
};

/* -------------------------------------------------------------------------- */

#endif // AER_RENDERER_SCENE_SKINNING_H_
