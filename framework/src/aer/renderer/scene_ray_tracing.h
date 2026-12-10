#ifndef AER_RENDERER_SCENE_RAY_TRACING_H_
#define AER_RENDERER_SCENE_RAY_TRACING_H_

#include <unordered_map>
#include <vector>

#include "aer/core/common.h"
#include "aer/backend/types.h"
#include "aer/world/ecs/hierarchy.h"
#include "aer/renderer/resources/device_asset.h"
#include "aer/renderer/rt/ray_tracing_view.h"

#include "aer/shaders/vertex_layout.h" // for material_shader_interop::RTGeometryData

class CommandEncoder;
class GpuPool;
class RenderContext;
class Skinning;

/* -------------------------------------------------------------------------- */

///
/// Scene-level ray tracing data :
///       TLAS, geometry table and skinned (dynamic) BLAS
///
/// Each frame :
///   - collect() gathers the instances of the scene,
///   - record() builds the TLAS of the ring slot (patching skinned instances first),
///   - view() exposes the result to the ray tracing fx.
///
class SceneRayTracing {
 private:
  static constexpr uint64_t kNoVersion = kInvalidIndexU64;

  // Rebuild skinned meshes BLAS every N frames to avoid drift.
  static constexpr uint32_t kSkinnedBLASRebuildPeriod = 60u;

 public:
  void setup(RenderContext const&, GpuPool&, uint32_t frames_in_flight);

  void release();

  /* When false skip building TLAS data (and free the GPU resources). */
  void set_enabled(bool enabled);

  [[nodiscard]]
  bool enabled() const noexcept { return enabled_; }

  /* Gather the instances & geometries of the scene. */
  void collect(ecs::Hierarchy&, Skinning const&);

  /* Build the TLAS of `ring_slot` (if its content is outdated). */
  void record(CommandEncoder const&, Skinning const&, uint32_t ring_slot);

  /* Current frame's ray tracing data.
   * Invalid when RT is disabled, nothing is traceable, or record() was not
   * called this frame. */
  [[nodiscard]]
  RayTracingView view(uint32_t ring_slot, VkDeviceAddress frame_data_address) const;

 private:
  /* BLAS of one dynamic entity, for one frame slot (refit every frame). */
  struct DynamicBLAS {
    backend::AccelerationStructure  blas{};
    DeviceMesh const*               mesh{};
    uint32_t                        since_rebuild{};
    bool                            built{};
    bool                            used{};
  };

  /* A dynamic instance of the TLAS (collected at update, patched at record). */
  struct DynamicInstance {
    entt::entity                    entity{};
    DeviceAsset const*              asset{};
    DeviceMesh const*               mesh{};
    uint32_t                        instance_index{};
    uint32_t                        first_geometry{};
    uint32_t                        first_job{};
  };

  struct Frame {
    struct Dynamic {
      std::unordered_map<entt::entity, DynamicBLAS> blas{};
      backend::Buffer scratch{};
      VkDeviceSize scratch_size{};
    };

    backend::AccelerationStructure  tlas{};
    backend::Buffer                 tlas_scratch{};
    backend::Buffer                 instances{};
    backend::Buffer                 geometry_table{};
    Dynamic                         dynamic{};
    uint32_t                        instance_capacity{};
    uint32_t                        geometry_capacity{};
    uint32_t                        instance_count{};
    uint64_t                        built_version{kNoVersion};
  };

 private:
  void releaseFrames();

  bool ensureFrame(Frame&);

  void recordDynamicBLAS(CommandEncoder const&, Skinning const&, Frame&);

 private:
  RenderContext const* context_ptr_{};
  GpuPool* pool_ptr_{};
  uint32_t frames_in_flight_{};

  bool enabled_{};
  uint64_t version_{};

  std::vector<VkAccelerationStructureInstanceKHR> instances_{};
  std::vector<VkAccelerationStructureInstanceKHR> prev_instances_{};
  std::vector<material_shader_interop::RTGeometryData> geometries_{};
  std::vector<material_shader_interop::RTGeometryData> prev_geometries_{};
  std::vector<Frame> frames_{};
  std::vector<DynamicInstance> dynamic_instances_{}; // (mainly skinned mesh currently)
};

/* -------------------------------------------------------------------------- */

#endif // AER_RENDERER_SCENE_RAY_TRACING_H_
