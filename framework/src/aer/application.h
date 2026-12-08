#ifndef AER_APPLICATION_H_
#define AER_APPLICATION_H_

/* -------------------------------------------------------------------------- */

#include <chrono>
using namespace std::chrono_literals;

#include "aer/settings.h"

#include "aer/core/common.h"
#include "aer/core/input/event_callbacks.h"
#include "aer/core/camera/camera.h"

#include "aer/platform/common.h"
#include "aer/platform/wm_interface.h"
#include "aer/platform/ui_controller.h"
#include "aer/platform/swapchain_interface.h"
#include "aer/platform/vulkan/swapchain.h" //

#include "aer/assets/asset_manager.h"

#include "aer/world/world.h"

#include "aer/renderer/render_context.h"
#include "aer/renderer/renderer.h"

/* -------------------------------------------------------------------------- */

class Application : public EventCallbacks
                  , public AppCmdCallbacks {
 public:
  Application() = default;

  virtual ~Application() = default;

  virtual AppSettings settings() const noexcept {
    return {};
  }

  int run(AppSettings const& app_settings, AppData_t app_data = {});

 protected:
  virtual bool setup() {
    return true;
  }

  virtual void release() {}

  [[nodiscard]]
  virtual std::vector<char const*> xrExtensions() const noexcept {
    return {};
  }

  /* User debug UI definition. */
  virtual void buildUI() {}

  /* User update before the internal scene tree. */
  virtual void update(float const dt) {}

  /* User update after the internal scene tree. */
  virtual void lateUpdate(float const dt) {}

  /* Default generic draw: draw internal scene tree, user pass then debug ui */
  virtual void draw(CommandEncoder const& cmd);

  /* User defined single draw pass to the swapchain. */
  virtual void drawPass(RenderPassEncoder const& pass) {}

  /* Default debug UI draw. */
  virtual void drawUI(CommandEncoder const& cmd);

 protected:
  [[nodiscard]]
  float elapsed_time() const noexcept;

  [[nodiscard]]
  float frame_time() const noexcept {
    return frame_time_;
  }

  [[nodiscard]]
  float delta_time() const noexcept {
    return frame_time_ - last_frame_time_;
  }

  [[nodiscard]]
  uint32_t frame_index() const noexcept {
    return frame_index_;
  }

  // --------------------
  [[nodiscard]]
  ecs::Hierarchy& scene_hierarchy() noexcept { return world_.scene(); }

  [[nodiscard]]
  ecs::Hierarchy const& scene_hierarchy() const noexcept { return world_.scene(); }

  [[nodiscard]]
  ecs::AnimationSystem& animation_system() noexcept { return world_.animation(); }

  [[nodiscard]]
  ecs::PhysicsSystem& physics_system() noexcept { return world_.physics(); }

  [[nodiscard]]
  ecs::RagdollSystem& ragdoll_system() noexcept { return world_.ragdoll(); }
  // --------------------

 private:
  [[nodiscard]]
  bool presetup(AppData_t app_data);

  [[nodiscard]]
  bool nextFrame(AppData_t app_data);

  void updateTimer() noexcept;

  void updateInternal() noexcept;

  void submitPhysicsDebugDraw(); //

  void mainloop(AppData_t app_data);

  bool resetSwapchain();

  void shutdown();

 protected:
  std::unique_ptr<WMInterface> wm_{};
  std::unique_ptr<OpenXRContext> xr_{};
  std::unique_ptr<UIController> ui_{};

  RenderContext context_{};
  World world_{};
  Renderer renderer_{};
  assets::AssetManager assets_{};

  VkExtent2D viewport_size_{}; // (to be removed)
  Camera camera_{};

 private:
  AppSettings settings_{};

  SwapchainInterface *swapchain_interface_{};
  std::unique_ptr<EventCallbacks> default_callbacks_{};

  // [non-XR only]
  VkSurfaceKHR surface_{};
  Swapchain swapchain_{};

  // |Android only]
  UserData user_data_{};

  // [Time tracker]
  std::chrono::time_point<std::chrono::high_resolution_clock> chrono_{};
  float frame_time_{};
  float last_frame_time_{};
  float frame_index_{};

  uint32_t rng_seed_{};
};

/* -------------------------------------------------------------------------- */

#endif