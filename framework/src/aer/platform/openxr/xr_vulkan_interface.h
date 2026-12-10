#ifndef AER_PLATFORM_OPENXR_XR_VULKAN_INTERFACE_H_
#define AER_PLATFORM_OPENXR_XR_VULKAN_INTERFACE_H_

/* -------------------------------------------------------------------------- */

#include "aer/gpu/device_factory.h"

#include "aer/platform/openxr/xr_common.h"
#include "aer/platform/openxr/xr_utils.h"
#include "aer/gpu/types.h"              // gpu::Image

// ----------------------------------------------------------------------------

struct XRVulkanInterface : public gpu::DeviceFactory {
 public:
  XRVulkanInterface(XrInstance instance, XrSystemId system_id)
    : instance_(instance)
    , system_id_(system_id)
  {}

  virtual ~XRVulkanInterface() {}

  // ----------------------

  VkResult createInstance(
    VkInstanceCreateInfo const* create_info,
    VkAllocationCallbacks const* allocator,
    VkInstance* instance
  ) override;

  void selectPhysicalDevice(
    VkInstance /*instance*/,
    VkPhysicalDevice* physical_device
  ) override;

  VkResult createDevice(
    VkPhysicalDevice physical_device,
    VkDeviceCreateInfo const* create_info,
    VkAllocationCallbacks const* allocator,
    VkDevice* device
  ) override;

  void onQueueBound(
    uint32_t queue_family_index,
    uint32_t queue_index
  ) noexcept override {
    binding_.queueFamilyIndex = queue_family_index;
    binding_.queueIndex = queue_index;
  }

  void onFragmentDensityMapSupport(bool supported) noexcept override {
    fragment_density_map_supported_ = supported;
  }

  // ----------------------

  [[nodiscard]]
  XrBaseInStructure const* binding() const noexcept {
    return reinterpret_cast<XrBaseInStructure const*>(&binding_);
  }

  [[nodiscard]]
  int64_t selectColorSwapchainFormat(std::vector<int64_t> const& formats) const;

  [[nodiscard]]
  bool createSwapchainImages(
    XrSwapchain swapchain,
    XrSwapchainCreateInfo const& info,
    bool use_foveation,
    std::vector<gpu::Image>& images,
    std::vector<gpu::Image>& fdms
  );

  void destroySwapchainImages(std::vector<gpu::Image>& images);

  [[nodiscard]]
  bool is_fragment_density_map_supported() const noexcept {
    return fragment_density_map_supported_;
  }

 private:
  XrResult xrCreateVulkanInstanceKHR(
    XrInstance instance,
    XrVulkanInstanceCreateInfoKHR *const createInfo,
    VkInstance* vulkanInstance,
    VkResult* vulkanResult
  ) const;

  XrResult xrGetVulkanGraphicsRequirements2KHR(
    XrInstance instance,
    XrSystemId systemId,
    XrGraphicsRequirementsVulkan2KHR* graphicsRequirements
  ) const;

  XrResult xrGetVulkanGraphicsDevice2KHR(
    XrInstance instance,
    XrVulkanGraphicsDeviceGetInfoKHR *const getInfo,
    VkPhysicalDevice* vulkanPhysicalDevice
  ) const;

  XrResult xrCreateVulkanDeviceKHR(
    XrInstance instance,
    XrVulkanDeviceCreateInfoKHR *const createInfo,
    VkDevice* vulkanDevice,
    VkResult* vulkanResult
  ) const;

 private:
  XrInstance instance_{XR_NULL_HANDLE};
  XrSystemId system_id_{XR_NULL_SYSTEM_ID};

  XrGraphicsBindingVulkan2KHR binding_{XR_TYPE_GRAPHICS_BINDING_VULKAN2_KHR};

  bool fragment_density_map_supported_{false};
};

// ----------------------------------------------------------------------------

#endif // AER_PLATFORM_OPENXR_XR_VULKAN_INTERFACE_H_
