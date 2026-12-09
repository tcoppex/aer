#ifndef AER_BACKEND_DEVICE_FACTORY_H_
#define AER_BACKEND_DEVICE_FACTORY_H_

#include "aer/backend/vulkan_wrapper.h"

namespace backend {

struct DeviceFactory {
  virtual ~DeviceFactory() = default;

  virtual VkResult createInstance(
    VkInstanceCreateInfo const* create_info,
    VkAllocationCallbacks const* allocator,
    VkInstance* instance
  ) = 0;

  virtual void selectPhysicalDevice(
    VkInstance instance,
    VkPhysicalDevice* physical_device
  ) = 0;

  virtual VkResult createDevice(
    VkPhysicalDevice physical_device,
    VkDeviceCreateInfo const* create_info,
    VkAllocationCallbacks const* allocator,
    VkDevice* device
  ) = 0;

  virtual void onQueueBound(
    uint32_t queue_family_index,
    uint32_t queue_index
  ) noexcept = 0;

  virtual void onFragmentDensityMapSupport(bool supported) noexcept = 0;
};

} // namespace backend

#endif // AER_BACKEND_DEVICE_FACTORY_H_
