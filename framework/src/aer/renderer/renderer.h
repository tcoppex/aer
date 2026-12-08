#ifndef AER_RENDERER_RENDERER_H_
#define AER_RENDERER_RENDERER_H_

/* -------------------------------------------------------------------------- */

#include <string>
#include <string_view>

#include "aer/core/common.h"
#include "aer/core/utils.h"

#include "aer/platform/vulkan/swapchain.h"
#include "aer/platform/vulkan/command_encoder.h"

#include "aer/renderer/render_context.h"
#include "aer/renderer/renderer_flags.h"
#include "aer/renderer/scene_renderer.h"
#include "aer/renderer/rt/ray_tracing_view.h"
#include "aer/renderer/resources/gpu_pool.h"
#include "aer/renderer/fx/debug_draw.h"
#include "aer/renderer/fx/material/material_fx_registry.h"
#include "aer/renderer/fx/skybox.h" //

/* -------------------------------------------------------------------------- */

//
//    Renderer
//
//  Owns :
//    - frames, targets, and swapchain
//    - internal rendering parameters
//    - Global fx techniques
//
class Renderer {
 public:
  struct FrameHandler {
    SwapchainInterface** swapchain_pptr{};
    FrameResourcesBuffer frames{};
    uint32_t index{};

    [[nodiscard]]
    SwapchainInterface& swapchain() const {
      LOG_CHECK(swapchain_pptr && *swapchain_pptr);
      return **swapchain_pptr;
    }

    [[nodiscard]]
    FrameResources& frame() { return frames[index]; }

    [[nodiscard]]
    FrameResources const& frame() const { return frames[index]; }

    [[nodiscard]]
    uint32_t frames_in_flight() const noexcept { return static_cast<uint32_t>(frames.size()); }

    void swapIndex() { index = (index + 1u) % swapchain().image_count(); }
  };

  using LoadCallback = std::function<void(entt::entity root, bool success)>;

 public:
  Renderer() = default;
  ~Renderer() = default;

  [[nodiscard]]
  bool init(
    RenderContext& context,
    SwapchainInterface** swapchain_ptr
  );

  void release();

  bool resize(uint32_t w, uint32_t h);

  [[nodiscard]]
  CommandEncoder& beginFrame(FrameHandler *frame_handler = nullptr);

  bool endFrame();

  void update(
    Camera const& camera,
    ecs::Hierarchy &scene,
    float elapsed_time
  );

  void render(RenderPassEncoder const& pass);

  /* Blit an image to the final default color image, before the swapchain. */
  void blitColor(
    CommandEncoder const& cmd,
    backend::Image const& src_image,
    VkImageLayout src_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
  ) const noexcept;

  // -- Ray tracing --

  /* Record current frame's acceleration structures. */
  void buildAccelerationStructures(CommandEncoder const& cmd);

 public:
  // --- Getters ---

  [[nodiscard]]
  RenderContext const& context() const noexcept { return *context_ptr_; }

  [[nodiscard]]
  SwapchainInterface& swapchain() const { return default_frame_handler_.swapchain(); }

  [[nodiscard]]
  backend::Image swapchain_image() const { return swapchain().current_image(); } //

  [[nodiscard]]
  uint32_t swapchain_image_count() const { return swapchain().image_count(); } //

  [[nodiscard]]
  uint32_t frames_in_flight() const noexcept { return default_frame_handler_.frames_in_flight(); }

  [[nodiscard]]
  uint32_t frame_slot() const noexcept { return default_frame_handler_.index; }

  [[nodiscard]]
  backend::RTInterface const& main_render_target() const noexcept {
    return *(default_frame_handler_.frame().main_rt);
  }

  [[nodiscard]]
  VkExtent2D surface_size() const noexcept { return main_render_target().surface_size(); }

  [[nodiscard]]
  bool is_swapchain_blit_enabled() const noexcept { return swapchain_blit_enabled_; }

  [[nodiscard]]
  bool is_foveated_rendering_enabled() const noexcept { return foveated_rendering_; }

  [[nodiscard]]
  Skybox& skybox() noexcept { return skybox_; }

  [[nodiscard]]
  float exposure() const noexcept { return exposure_ev_; }

  [[nodiscard]]
  Tonemapping tonemapping() const noexcept { return tonemapping_; }

  [[nodiscard]]
  vec2 near_fade() const noexcept { return near_fade_; }

  [[nodiscard]] // [[deprecated]]
  GpuPool& gpu_pool() noexcept { return gpu_pool_; }

  assets::AssetUploader& uploader() noexcept { return gpu_pool_; }

  [[nodiscard]]
  LightManager& lights() noexcept { return scene_renderer_.light_manager(); } //

  [[nodiscard]]
  DebugDraw& debug_draw() noexcept { return debug_draw_; }

  /* Data to trace the current frame (invalid if nothing can be traced). */
  [[nodiscard]]
  RayTracingView ray_tracing_view() const;

  // --- Setters ---

  void set_clear_color(vec4 const& color) {
    for (auto & frame : default_frame_handler_.frames) {
      frame.main_rt->set_color_clear_value({
        .float32 = { color.x, color.y, color.z, color.w }
      });
    }
  }

  void set_swapchain_blit_enabled(bool enabled) noexcept { swapchain_blit_enabled_ = enabled; }

  void set_foveated_rendering_enabled(bool enabled) noexcept { foveated_rendering_ = enabled; }

  void set_rasterization_enabled(bool enabled); //

  /* Display transform applied to the lighting (exposure in EV stops, 0 = neutral). */
  void set_exposure(float ev) noexcept { exposure_ev_ = ev; }

  void set_tonemapping(Tonemapping tonemapping) noexcept { tonemapping_ = tonemapping; }

  void set_near_fade(float hidden, float visible) noexcept {
    near_fade_ = vec2(hidden, std::max(visible, hidden));
  }

  bool setRayTracingEnabled(bool enabled); //

  /* Load an HDR environment (initializes the skybox on first call). */
  bool setSkybox(std::string_view hdr_filename, float hdr_intensity = 1.0f);

 private:
  void initViewResources();

  void releaseViewResources();

 private:
  /* Blit the main rt color to the swapchain */
  void blitColorToSwapchain(FrameHandler const& frame_handler);

  [[nodiscard]]
  VkFormat color_format() const noexcept { return context_ptr_->default_color_format(); }

  [[nodiscard]]
  VkFormat depth_stencil_format() const noexcept { return context_ptr_->default_depth_stencil_format(); }

  [[nodiscard]]
  VkSampleCountFlagBits sample_count() const noexcept { return context_ptr_->default_sample_count(); }

 private:
  /* Non owning References. */
  RenderContext* context_ptr_{};

  // --- Frame ---

  /* Internal / Default renderer target. */
  FrameHandler default_frame_handler_{};

  /* Current render pass frame handler for changing target. */
  FrameHandler* binded_frame_handler_{nullptr};

  // --- Rendering States ---

  /* Control whether the RT color should be blit to the swapchain or not. */
  bool swapchain_blit_enabled_{true};

  /* [XR] Control whether to use fragment density map when available. */
  bool foveated_rendering_{true};

  /* Display transform (the swapchain blit does the sRGB encoding). */
  float exposure_ev_{0.0f};
  Tonemapping tonemapping_{Tonemapping::PBRNeutral};

  /* Near camera screen-door fade (x: hidden distance, y: visible distance, y <= 0 : off). */
  vec2 near_fade_{};

  // --- Scene ---

  /* Scene shaders + materials parameters */
  MaterialFxRegistry material_fx_registry_{};

  /* Scene device memory: vertex/index buffers, images + texture array, .. */
  GpuPool gpu_pool_{};

  /* Rendering subsystems */
  SceneRenderer scene_renderer_{};

  /* Immediate mode debug draw helper */
  DebugDraw debug_draw_{};

  Skybox skybox_{};
  bool skybox_initialized_{};
};

/* -------------------------------------------------------------------------- */

#endif // AER_RENDERER_RENDERER_H_
