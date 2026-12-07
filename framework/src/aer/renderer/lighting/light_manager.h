#ifndef AER_RENDERER_LIGHTING_LIGHT_MANAGER_H_
#define AER_RENDERER_LIGHTING_LIGHT_MANAGER_H_

#include <memory>
#include <vector>

#include "aer/core/common.h"
#include "aer/platform/vulkan/types.h"
#include "aer/world/ecs/hierarchy.h"
#include "aer/renderer/lighting/lighting_technique.h"

class RenderContext;

/* -------------------------------------------------------------------------- */

///
/// Gathers the scene lights and uploads them, with the lighting header, to a
/// per-frame slice of a ring buffer.
///
class LightManager {
 public:
  static constexpr uint32_t kMaxLights = 1024u;

 private:
  static constexpr VkDeviceSize kHeaderSize = 64u;
  static constexpr VkDeviceSize kSliceAlignment = 256u;

  using LightData = lighting_shader_interop::LightData;

 public:
  bool setup(RenderContext const& context, uint32_t frames_in_flight);

  void release();

  /* Collect the lights of the scene (directional first). */
  void update(ecs::Hierarchy& scene);

  /* Write the frame's slice. */
  void upload(uint32_t ring_slot);

  /* Address of the current LightingData (0 before the first upload). */
  [[nodiscard]]
  VkDeviceAddress address() const noexcept {
    return address_;
  }

  [[nodiscard]]
  uint32_t light_count() const noexcept {
    return static_cast<uint32_t>(lights_.size());
  }

  [[nodiscard]]
  LightingTechnique const& technique() const noexcept {
    return *technique_;
  }

  /* When the scene has no directional light, a default sun is used. */
  void set_fallback_sun_enabled(bool enabled) noexcept {
    fallback_sun_enabled_ = enabled;
  }

 private:
  RenderContext const* context_ptr_{};

  // (shared_ptr : SceneRenderer::release() resets itself with `*this = {}`,
  //  which requires copyable members)
  std::shared_ptr<LightingTechnique> technique_{};

  backend::Buffer buffer_{};
  VkDeviceSize    slice_stride_{};
  VkDeviceAddress address_{};

  std::vector<LightData> directionals_{};   // (scratch)
  std::vector<LightData> positionals_{};    // (scratch)
  std::vector<LightData> lights_{};
  uint32_t directional_count_{};

  bool fallback_sun_enabled_{true};
  bool overflow_warned_{};
};

/* -------------------------------------------------------------------------- */

#endif // AER_RENDERER_LIGHTING_LIGHT_MANAGER_H_