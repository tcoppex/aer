#define VMA_IMPLEMENTATION
#define VMA_LEAK_LOG_FORMAT(format, ...)        \
  {                                             \
    fprintf(stderr, (format), __VA_ARGS__);     \
    fprintf(stderr, "\n");                      \
  }

#include "aer/gpu/allocator.h"

#include <algorithm>

#include "aer/gpu/utils.h"
#include "aer/core/utils.h"

namespace gpu {

/* -------------------------------------------------------------------------- */

void Allocator::init(VmaAllocatorCreateInfo alloc_create_info) {
  device_ = alloc_create_info.device;

  VmaVulkanFunctions const functions{
    .vkGetInstanceProcAddr = vkGetInstanceProcAddr,
    .vkGetDeviceProcAddr = vkGetDeviceProcAddr,
  };

  alloc_create_info.pVulkanFunctions = &functions;
  alloc_create_info.flags = VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT
                          | VMA_ALLOCATOR_CREATE_KHR_MAINTENANCE4_BIT
                          | VMA_ALLOCATOR_CREATE_KHR_MAINTENANCE5_BIT
                   ;
  vmaCreateAllocator(&alloc_create_info, &handle_);
}

// ----------------------------------------------------------------------------

void Allocator::release() {
  clearStagingBuffers();
  vmaDestroyAllocator(handle_);
}

// ----------------------------------------------------------------------------

VkDeviceSize Allocator::getDeviceLocalBudgetLeft() const {
  VkPhysicalDeviceMemoryProperties const* props{};
  vmaGetMemoryProperties(handle_, &props);

  VmaBudget budgets[VK_MAX_MEMORY_HEAPS]{};
  vmaGetHeapBudgets(handle_, budgets);

  VkDeviceSize left{};
  for (uint32_t i = 0; i < props->memoryHeapCount; ++i) {
    if (props->memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) {
      auto const& b = budgets[i];
      left = std::max<VkDeviceSize>(left, (b.budget > b.usage) ? (b.budget - b.usage) : 0u);
    }
  }
  return left;
}

// ----------------------------------------------------------------------------

gpu::Buffer Allocator::createBuffer(
  std::string const& name,
  VkDeviceSize size,
  VkBufferUsageFlags2KHR const usage,
  VmaMemoryUsage const memory_usage,
  VmaAllocationCreateFlags const flags
) const {
  gpu::Buffer buffer{};

  if constexpr (kAutoAlignBufferSize) {
    if (auto const new_size{ utils::AlignTo256(size) }; new_size != size) {
      LOGW("{}: change {}size from {} to {}.", __FUNCTION__, name.empty() ? "" : name + " ", uint32_t(size), uint32_t(new_size));
      size = new_size;
    }
  }

  auto buffer_create_info = VkBufferCreateInfo{
    .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
    .pNext = nullptr,
    .size = size,
    // .usage = static_cast<VkBufferUsageFlags>(usage) | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
    .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
  };

#if 1
  // [to use maintenance5]
  auto const usage_flag2_info = VkBufferUsageFlags2CreateInfoKHR{
    .sType = VK_STRUCTURE_TYPE_BUFFER_USAGE_FLAGS_2_CREATE_INFO_KHR,
    .usage = usage | VK_BUFFER_USAGE_2_SHADER_DEVICE_ADDRESS_BIT,
  };
  buffer_create_info.pNext = &usage_flag2_info;
  buffer_create_info.usage = VkBufferUsageFlags{0};
#endif

  auto alloc_create_info = VmaAllocationCreateInfo{
    .flags = flags,
    .usage = memory_usage,
  };
  auto result_alloc_info = VmaAllocationInfo{};

  CHECK_VK(vmaCreateBuffer(
    handle_,
    &buffer_create_info,
    &alloc_create_info,
    &buffer.buffer,
    &buffer.allocation,
    &result_alloc_info
  ));
  buffer.mapped_data = result_alloc_info.pMappedData;

  // Name the buffer for debugging.
  if (!name.empty()) {
    vk_utils::SetDebugObjectName(device_, buffer.buffer, name);
  }

  // Retrieve the buffer address.
  {
    auto const buffer_device_addr_info = VkBufferDeviceAddressInfoKHR{
      .sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO_KHR,
      .buffer = buffer.buffer,
    };
    buffer.address = vkGetBufferDeviceAddress(device_, &buffer_device_addr_info);
  }

  return buffer;
}

// ----------------------------------------------------------------------------

gpu::Buffer Allocator::createStagingBuffer(
  size_t const bytesize,
  void const* host_data,
  size_t host_data_size
) const {
  LOG_CHECK( host_data_size <= bytesize );

  // TODO : use a pool to reuse some staging buffer.

  // Create buffer.
  gpu::Buffer staging_buffer{createBuffer(
    static_cast<VkDeviceSize>(bytesize),
    VK_BUFFER_USAGE_TRANSFER_SRC_BIT, //
    VMA_MEMORY_USAGE_CPU_TO_GPU,
    VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT
  )};
  // Map host data to device.
  if (host_data != nullptr) {
    writeBuffer(
      staging_buffer,
      host_data,
      (host_data_size > 0u) ? host_data_size : bytesize
    );
  }
  staging_buffers_.push_back(staging_buffer);
  return staging_buffer;
}

// ----------------------------------------------------------------------------

size_t Allocator::writeBuffer(
  gpu::Buffer const& dst_buffer,
  size_t const dst_offset,
  void const* host_data,
  size_t const host_offset,
  size_t const bytesize
) const {
  LOG_CHECK( host_data != nullptr );
  LOG_CHECK( dst_buffer.valid() );
  LOG_CHECK( bytesize > 0 );

  void *device_data = nullptr;
  CHECK_VK( vmaMapMemory(handle_, dst_buffer.allocation, &device_data) );

  memcpy(static_cast<char*>(device_data) + dst_offset,
         static_cast<const char*>(host_data) + host_offset, bytesize);

  vmaUnmapMemory(handle_, dst_buffer.allocation);

  return dst_offset + bytesize;
}

// ----------------------------------------------------------------------------

void Allocator::clearStagingBuffers() const {
  for (auto const& staging_buffer : staging_buffers_) {
    destroyBuffer(staging_buffer);
  }
  staging_buffers_.clear();
}

// ----------------------------------------------------------------------------

gpu::Image Allocator::createImage(
  VkImageCreateInfo const& image_info,
  VkImageViewCreateInfo view_info,
  VmaMemoryUsage memory_usage
) const {
  LOG_CHECK( view_info.format == image_info.format );
  LOG_CHECK( image_info.format != VK_FORMAT_UNDEFINED );
  LOG_CHECK( image_info.extent.width > 0 && image_info.extent.height > 0 );

  gpu::Image image{};

  auto alloc_create_info = VmaAllocationCreateInfo{
    .usage = memory_usage, //
  };

  VmaAllocationInfo alloc_info{};
  CHECK_VK(vmaCreateImage(
    handle_,
    &image_info,
    &alloc_create_info,
    &image.image,
    &image.allocation,
    &alloc_info
  ));
  image.format = image_info.format;

  view_info.image = image.image;
  CHECK_VK(vkCreateImageView(device_, &view_info, nullptr, &image.view));

  return image;
}

// ----------------------------------------------------------------------------

void Allocator::destroyImage(gpu::Image &image) const {
  if (!image.valid()) {
    return;
  }
  vmaDestroyImage(handle_, image.image, image.allocation);
  image.image = VK_NULL_HANDLE;
  if (image.view != VK_NULL_HANDLE) {
    vkDestroyImageView(device_, image.view, nullptr);
    image.view = VK_NULL_HANDLE;
  }
}

/* -------------------------------------------------------------------------- */

VmaVirtualBlock Allocator::createVirtualBlock(VkDeviceSize const size) const {
  LOG_CHECK(size > 0);
  auto blockInfo = VmaVirtualBlockCreateInfo{
    .size = size
  };
  VmaVirtualBlock block = VK_NULL_HANDLE;
  CHECK_VK( vmaCreateVirtualBlock(&blockInfo, &block) );
  return block;
}

// ----------------------------------------------------------------------------

void Allocator::destroyVirtualBlock(VmaVirtualBlock const block) const {
  if (block != VK_NULL_HANDLE) {
    vmaDestroyVirtualBlock(block);
  }
}

// ----------------------------------------------------------------------------

bool Allocator::allocateVirtual(
  VmaVirtualBlock const block,
  VkDeviceSize const size,
  VkDeviceSize const alignment,
  VmaVirtualAllocation *out_allocation,
  VkDeviceSize *out_offset
) const {
  LOG_CHECK(size > 0);
  auto const allocInfo = VmaVirtualAllocationCreateInfo{
    .size = size,
    .alignment = alignment,
  };
  return vmaVirtualAllocate(block, &allocInfo, out_allocation, out_offset) == VK_SUCCESS;
}

// ----------------------------------------------------------------------------

void Allocator::freeVirtual(
  VmaVirtualBlock const block,
  VmaVirtualAllocation const allocation
) const {
  vmaVirtualFree(block, allocation);
}

/* -------------------------------------------------------------------------- */

} // namespace "gpu"
