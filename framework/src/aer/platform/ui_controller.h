#ifndef AER_PLATFORM_UI_UI_CONTROLLER_H_
#define AER_PLATFORM_UI_UI_CONTROLLER_H_

/* -------------------------------------------------------------------------- */

#include "aer/core/common.h"
#include "aer/backend/context.h"
#include "aer/backend/swapchain_interface.h"

#include "aer/platform/wm_interface.h"
#include "aer/platform/imgui_wrapper.h" //

class CommandEncoder;
class SwapchainInterface;
class RTInterface;

/* -------------------------------------------------------------------------- */

class UIController {
 public:
  UIController() = default;
  virtual ~UIController() {}

  [[nodiscard]]
  bool init(
    Context const& context,
    backend::RTInterface const& main_rt,  // or VkFormat main_resolve_format
    SwapchainInterface const* swapchain,  // or uint32_t swapchain_image_count
    WMInterface const& wm
  );

  void release(Context const& context);

  void beginFrame();

  void endFrame();

  void draw(
    CommandEncoder const& cmd,
    VkImageView image_view,
    VkExtent2D surface_size
  );

 protected:
  virtual void setupStyles();

 private:
  WMInterface const* wm_ptr_{};
  VkDescriptorPool imgui_descriptor_pool_{}; //

  // std::unique_ptr<backend::RTInterface> render_target_{};
};

/* -------------------------------------------------------------------------- */

#endif // AER_PLATFORM_UI_UI_CONTROLLER_H_