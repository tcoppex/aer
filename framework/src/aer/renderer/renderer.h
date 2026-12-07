#ifndef AER_RENDERER_RENDERER_H_
#define AER_RENDERER_RENDERER_H_

/* -------------------------------------------------------------------------- */

#include <string>
#include <string_view>
#include <functional>
#include <future>
#include <optional>
#include <unordered_map>
#include <vector>

#include "aer/core/common.h"
#include "aer/core/utils.h"

#include "aer/platform/vulkan/swapchain.h"
#include "aer/platform/vulkan/command_encoder.h"

#include "aer/assets/load_options.h"
#include "aer/assets/asset.h"

#include "aer/world/ecs/hierarchy.h"
#include "aer/world/ecs/animation/animation_system.h"
#include "aer/world/ecs/physics/physics_system.h"
#include "aer/world/ecs/ragdoll/ragdoll_system.h"

#include "aer/renderer/render_context.h"
#include "aer/renderer/gpu_pool.h"
#include "aer/renderer/renderer_flags.h"
#include "aer/renderer/scene_renderer.h"
#include "aer/renderer/ray_tracing_view.h"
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
//    - (tmp?) global fx techniques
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
  bool init(RenderContext& context, SwapchainInterface** swapchain_ptr);

  void release();

  bool resize(uint32_t w, uint32_t h);

  [[nodiscard]]
  CommandEncoder& beginFrame(FrameHandler *frame_handler = nullptr);

  bool endFrame();

  void update(Camera const& camera, float elapsed_time);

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

  // -- Scene --

  [[nodiscard]]
  AssetHandle loadAsset(std::string_view filename, assets::LoadOptions = {});

  bool releaseAsset(AssetHandle);

  // [rename instantiate?]
  entt::entity createInstance(
    AssetHandle,
    entt::entity parent = entt::null,
    mat4 const& local = lina::identity
  );

  void destroyInstance(entt::entity instance_root);

  /* Load a glTF file and instantiate it.
   * The asset is cached by (filename, options) : loading the same file again
   * instantiates the asset already on the device.
   * It stays alive until `releaseAsset` (once no instance remains) or shutdown.  */
  entt::entity load(
    std::string_view filename,
    entt::entity parent = entt::null,
    mat4 const& local = lina::identity, // (switch to Transform?)
    assets::LoadOptions = {}
  );

  /* Asynchronous version of `load`.
   *
   * Returns right away an empty instance root the caller can move,
   * parent to or destroy. The file is parsed on a worker thread, then its
   * content is uploaded and instantiated under that root from `update()`.
   *
   * `on_loaded` is called once when done, success or not. It is not called if
   * the root is destroyed before the load completes.

   * Uses the same cache as load : an asset already on the device is only instantiated.
   */
  entt::entity loadAsync(
    std::string_view filename,
    entt::entity parent = entt::null,
    mat4 const& local = lina::identity,
    assets::LoadOptions = {},
    LoadCallback on_loaded = {}
  );

  /* True while the instance root is waiting for its async load. */
  [[nodiscard]]
  bool isLoading(entt::entity instance_root) const {
    auto const& reg = scene_tree_.registry;
    return reg.valid(instance_root)
        && reg.all_of<ecs::component::Loading>(instance_root);
  }

  /* Number of async loads not committed yet. */
  [[nodiscard]]
  size_t pending_load_count() const noexcept { return pending_loads_.size(); }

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

  [[nodiscard]]
  GpuPool& gpu_pool() noexcept { return gpu_pool_; }

  [[nodiscard]]
  GpuPool const& gpu_pool() const noexcept { return gpu_pool_; }

  [[nodiscard]]
  ecs::Hierarchy& scene() noexcept { return scene_tree_; }

  [[nodiscard]]
  ecs::Hierarchy const& scene() const noexcept { return scene_tree_; }

  [[nodiscard]]
  LightManager& lights() noexcept { return scene_renderer_.light_manager(); } //

  [[nodiscard]]
  ecs::AnimationSystem& animation() noexcept { return animation_system_; }

  [[nodiscard]]
  ecs::PhysicsSystem& physics() noexcept { return physics_system_; }

  [[nodiscard]]
  ecs::RagdollSystem& ragdoll() noexcept { return ragdoll_system_; }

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
  /* Cache key of the assets loaded by `load` / `loadAsync`. */
  struct AssetKey {
    std::string filename{};
    assets::LoadOptions options{};
    bool operator==(AssetKey const&) const = default;
  };

  struct AssetKeyHash {
    size_t operator()(AssetKey const& k) const noexcept {
      size_t h = std::hash<std::string>{}(k.filename);
      h = utils::HashCombine(h, k.options.keep_raw_attributes);
      h = utils::HashCombine(h, k.options.keep_indexing_format);
      h = utils::HashCombine(h, k.options.load_animations);
      h = utils::HashCombine(h, k.options.animation_framerate);
      return h;
    }
  };

  void initViewResources();

  void releaseViewResources();

  void updatePhysicsDebugDraw(Camera const& camera);

  /* Upload and instantiate the async loads completed by the workers. */
  void commitPendingLoads(float time);

  /* Handle of the cached asset for `key`, invalid if none (or released since). */
  [[nodiscard]]
  AssetHandle findCachedAsset(AssetKey const& key);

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

  // ------------------------
  /* Display transform (the swapchain blit does the sRGB encoding). */
  float exposure_ev_{0.0f};
  Tonemapping tonemapping_{Tonemapping::PBRNeutral};

  /* Near camera screen-door fade (x: hidden distance, y: visible distance, y <= 0 : off). */
  vec2 near_fade_{};
  // ------------------------

  // --- Scene ---

  /* Assets being loaded by workers, committed from `update()`. */
  struct PendingLoad {
    entt::entity root{entt::null};
    AssetKey key{};
    LoadCallback on_loaded{};
    AssetHandle cached{};
    std::future<std::optional<assets::Asset>> future{};
  };
  std::vector<PendingLoad> pending_loads_{};

  /* Assets loaded by `load` / `loadAsync`, by (filename, options). */
  std::unordered_map<AssetKey, AssetHandle, AssetKeyHash> asset_cache_{};

  /* Scene shaders + materials parameters */
  MaterialFxRegistry material_fx_registry_{};

  /* Scene device memory: vertex/index buffers, images + texture array, .. */
  GpuPool gpu_pool_{};

  // [integrate to Hierarchy ?]
  // -----------------
  /* Scene hierarchy */
  ecs::Hierarchy scene_tree_{};

  /* Scene skeletal animations */
  ecs::AnimationSystem animation_system_{};

  /* Scene rigid body physics */
  ecs::PhysicsSystem physics_system_{};

  /* Scene ragdolls (physics bodies following skinned instances) */
  ecs::RagdollSystem ragdoll_system_{};
  // -----------------

  /* Rendering subsystems */
  SceneRenderer scene_renderer_{};

  /* Immediate mode debug draw helper */
  DebugDraw debug_draw_{};

  // --- miscs ---
  Skybox skybox_{};
  bool skybox_initialized_{};
};

/* -------------------------------------------------------------------------- */

#endif // AER_RENDERER_RENDERER_H_
