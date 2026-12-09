#include "aer/backend/context.h"
#include "aer/backend/utils.h"
#include "aer/core/utils.h" // for ExtractBasename

/* -------------------------------------------------------------------------- */

bool Context::init(
  std::string_view app_name,
  std::vector<char const*> const& instance_extensions,
  backend::DeviceFactory *device_factory
) {
  CHECK_VK(volkInitialize());

  device_factory_ = device_factory;
  initInstance(app_name, instance_extensions);
  selectGPU();

  if (!initDevice()) {
    return false;
  }

  /* Create a transient CommandPool for temporary command buffers. */
  {
    VkCommandPoolCreateInfo command_pool_create_info{
      .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
      .flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT,
    };
    for (uint32_t i = 0u; i < static_cast<uint32_t>(TargetQueue::kCount); ++i) {
      auto const target = static_cast<TargetQueue>(i);
      command_pool_create_info.queueFamilyIndex = queue(target).family_index;
      CHECK_VK(vkCreateCommandPool(
        handle_, &command_pool_create_info, nullptr, &transient_command_pools_[target]
      ));
      setDebugObjectName(transient_command_pools_[target],
        "Context::TransientCommandPool::" + std::to_string(i)
      );
    }
  }

  allocator_.init({
    .physicalDevice = gpu_,
    .device = handle_,
    .instance = instance_,
  });

  LOGD("--------------------------------------------\n");

  return true;
}

// ----------------------------------------------------------------------------

void Context::release() {
  vkDeviceWaitIdle(handle_);

  allocator_.release();
  for (auto &pool : transient_command_pools_) {
    vkDestroyCommandPool(handle_, pool, nullptr); //
  }
  vkDestroyDevice(handle_, nullptr);

  vkDestroyDebugUtilsMessengerEXT(instance_, debug_utils_messenger_, nullptr);
  vkDestroyInstance(instance_, nullptr);
}

// ----------------------------------------------------------------------------

uint32_t Context::findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) const {
  auto const& props = memory_properties();
  LOG_CHECK(props.memoryTypeCount > 0);

  for (uint32_t i = 0; i < props.memoryTypeCount; ++i) {
    if ((typeFilter & (1 << i))
     && (props.memoryTypes[i].propertyFlags & properties) == properties) {
      return i;
    }
  }

  return kInvalidIndexU32;
}

// ----------------------------------------------------------------------------

VkSampleCountFlags Context::sample_counts() const noexcept {
  auto const& limits = properties_.gpu2.properties.limits;
  return limits.framebufferColorSampleCounts
       & limits.framebufferDepthSampleCounts
       // & limits.framebufferStencilSampleCounts
       // & limits.framebufferNoAttachmentsSampleCounts
       ;
}

// ----------------------------------------------------------------------------

VkSampleCountFlagBits Context::max_sample_count() const noexcept {
  std::array<VkSampleCountFlagBits, 6> constexpr kSampleCountBits{
    VK_SAMPLE_COUNT_64_BIT,
    VK_SAMPLE_COUNT_32_BIT,
    VK_SAMPLE_COUNT_16_BIT,
    VK_SAMPLE_COUNT_8_BIT,
    VK_SAMPLE_COUNT_4_BIT,
    VK_SAMPLE_COUNT_2_BIT,
  };

  auto const counts = sample_counts();

  // [we could return 'counts' as the bitmask of all accepted values, but we
  // return the max value instead]
  for (auto flagbit : kSampleCountBits) {
    if (counts & flagbit) {
      return flagbit;
    }
  }
  return VK_SAMPLE_COUNT_1_BIT;
}

// ----------------------------------------------------------------------------

backend::Image Context::createImage(
  std::string_view label,
  VkImageViewType image_view_type,
  VkExtent3D size,
  uint32_t levels,
  uint32_t layers,
  VkSampleCountFlagBits samples,
  VkFormat format,
  VkImageUsageFlags usage,
  VkImageCreateFlags create_flags
) const {
  // -----------
  VkImageAspectFlags aspect_mask{ VK_IMAGE_ASPECT_COLOR_BIT };
  if (vk_utils::IsValidStencilFormat(format)) {
    usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    aspect_mask = VK_IMAGE_ASPECT_DEPTH_BIT
                | VK_IMAGE_ASPECT_STENCIL_BIT
                ;
  }
  // -----------

  VkImageType image_type{};
  switch(image_view_type) {
    case VK_IMAGE_VIEW_TYPE_1D:
    case VK_IMAGE_VIEW_TYPE_1D_ARRAY:
      image_type = VK_IMAGE_TYPE_1D;
    break;

    case VK_IMAGE_VIEW_TYPE_2D:
    case VK_IMAGE_VIEW_TYPE_2D_ARRAY:
    case VK_IMAGE_VIEW_TYPE_CUBE:
    case VK_IMAGE_VIEW_TYPE_CUBE_ARRAY:
      image_type = VK_IMAGE_TYPE_2D;
    break;

    case VK_IMAGE_VIEW_TYPE_3D:
      image_type = VK_IMAGE_TYPE_3D;
    break;

    default:
      LOGD("unhandled switch case {}", uint32_t(image_view_type));
    break;
  };

  // -----------
  if (layers > 1u) {
    if (image_type == VK_IMAGE_TYPE_2D) {
      create_flags |= VK_IMAGE_CREATE_2D_ARRAY_COMPATIBLE_BIT; //
    }
  }
  // -----------

  auto const image_info = VkImageCreateInfo{
    .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
    .pNext = nullptr,
    .flags = create_flags,
    .imageType = image_type,
    .format = format,
    .extent = size,
    .mipLevels = levels,
    .arrayLayers = layers,
    .samples = samples,
    .tiling = VK_IMAGE_TILING_OPTIMAL,
    .usage = usage,
    .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
  };

  auto const view_info = VkImageViewCreateInfo{
    .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
    .pNext = nullptr,
    .image = VK_NULL_HANDLE,
    .viewType = image_view_type,
    .format = format,
    .components = {
      VK_COMPONENT_SWIZZLE_R,
      VK_COMPONENT_SWIZZLE_G,
      VK_COMPONENT_SWIZZLE_B,
      VK_COMPONENT_SWIZZLE_A,
    },
    .subresourceRange = {
      .aspectMask = aspect_mask,
      .baseMipLevel = 0u,
      .levelCount = image_info.mipLevels,
      .baseArrayLayer = 0u,
      .layerCount = image_info.arrayLayers,
    },
  };

  auto image = createImage(image_info, view_info);

  if (!label.empty()) {
    setDebugObjectName(image.image, std::string(label));
  }

  return image;
}

// ----------------------------------------------------------------------------

backend::ShaderModule Context::createShaderModule(
  std::string_view directory,
  std::string_view shader_name
) const {
  return {
    .handle = vk_utils::CreateShaderModule(
      handle_,
      directory.data(),
      shader_name.data()
    ),
    .basename = utils::ExtractBasename(shader_name, true),
  };
}

// ----------------------------------------------------------------------------

std::vector<backend::ShaderModule> Context::createShaderModules(
  std::string_view directory, 
  std::vector<std::string_view> const& shader_names
) const {
  std::vector<backend::ShaderModule> shaders{};
  shaders.reserve(shader_names.size());
  for (auto name : shader_names) {
    shaders.push_back(createShaderModule(directory, name));
  }
  return shaders;
}

// ----------------------------------------------------------------------------

backend::ShaderModule Context::createShaderModule(std::string_view filepath) const {
  return createShaderModule("", filepath); //
}

// ----------------------------------------------------------------------------

std::vector<backend::ShaderModule> Context::createShaderModules(
  std::vector<std::string_view> const& filepaths
) const {
  return createShaderModules("", filepaths); //
}

// ----------------------------------------------------------------------------

void Context::releaseShaderModule(backend::ShaderModule const& shader) const {
  vkDestroyShaderModule(handle_, shader.handle, nullptr);
}

// ----------------------------------------------------------------------------

void Context::releaseShaderModules(
  std::vector<backend::ShaderModule> const& shaders
) const {
  for (auto const& shader : shaders) {
    vkDestroyShaderModule(handle_, shader.handle, nullptr);
  }
}

// ----------------------------------------------------------------------------

void Context::resetCommandPool(VkCommandPool command_pool, VkCommandPoolResetFlags flags) const noexcept {
  CHECK_VK( vkResetCommandPool(handle_, command_pool, flags) );
}

// ----------------------------------------------------------------------------

void Context::destroyCommandPool(VkCommandPool command_pool) const noexcept {
  vkDestroyCommandPool(handle_, command_pool, nullptr);
}

// ----------------------------------------------------------------------------

void Context::freeCommandBuffers(
  VkCommandPool command_pool,
  std::vector<VkCommandBuffer> const& command_buffers
) const noexcept {
  vkFreeCommandBuffers(
    handle_,
    command_pool,
    static_cast<uint32_t>(command_buffers.size()),
    command_buffers.data()
  );
}

// ----------------------------------------------------------------------------

void Context::freeCommandBuffer(
  VkCommandPool command_pool,
  VkCommandBuffer command_buffer
) const noexcept {
  vkFreeCommandBuffers(handle_, command_pool, 1u, &command_buffer);
}

// ----------------------------------------------------------------------------

VkQueryPool Context::createQueryPool(
  VkQueryType queryType,
  uint32_t const count
) const noexcept {
  auto createInfo = VkQueryPoolCreateInfo{
    .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
    .queryType = queryType,
    .queryCount = count
  };
  VkQueryPool queryPool{};
  vkCreateQueryPool(handle_, &createInfo, nullptr, &queryPool);
  return queryPool;
}

// ----------------------------------------------------------------------------

VkResult Context::getQueryPoolResults(
  VkQueryPool queryPool,
  uint32_t firstQuery,
  uint32_t queryCount,
  size_t dataSize,
  void* pData,
  VkDeviceSize stride,
  VkQueryResultFlags flags
) const noexcept {
  return vkGetQueryPoolResults(
    handle_, queryPool, firstQuery, queryCount, dataSize, pData, stride, flags
  );
}

// ----------------------------------------------------------------------------

void Context::destroyQueryPool(VkQueryPool queryPool) const noexcept {
  vkDestroyQueryPool(handle_, queryPool, nullptr);
}

// ----------------------------------------------------------------------------

CommandEncoder Context::createTransientCommandEncoder(
  Context::TargetQueue const& target_queue
) const {
  VkCommandBuffer cmd{};
  VkCommandBufferAllocateInfo const alloc_info{
    .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
    .commandPool = transient_command_pools_[target_queue],
    .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
    .commandBufferCount = 1u,
  };
  CHECK_VK(vkAllocateCommandBuffers(handle_, &alloc_info, &cmd));

  auto encoder = CommandEncoder(
    cmd,
    static_cast<uint32_t>(target_queue),
    handle_,
    &allocator_
  );
  encoder.begin();

  return encoder;
}

// ----------------------------------------------------------------------------

void Context::finishTransientCommandEncoder(
  CommandEncoder const& encoder
) const {
  encoder.end();

  VkFenceCreateInfo const fence_info{
    .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
  };
  VkFence fence;
  CHECK_VK( vkCreateFence(handle_, &fence_info, nullptr, &fence) );

  VkCommandBufferSubmitInfo const cb_submit_info{
    .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
    .commandBuffer = encoder.handle(),
  };
  VkSubmitInfo2 const submit_info_2{
    .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
    .commandBufferInfoCount = 1u,
    .pCommandBufferInfos = &cb_submit_info,
  };

  auto const target_queue{
    static_cast<TargetQueue>(encoder.target_queue_index())
  };

  CHECK_VK( vkQueueSubmit2(queue(target_queue).handle, 1u, &submit_info_2, fence) );

  CHECK_VK( vkWaitForFences(handle_, 1u, &fence, VK_TRUE, 600000000ULL) ); // UINT64_MAX
  vkDestroyFence(handle_, fence, nullptr); // todo: use vkResetFences

  VkCommandBuffer command_buffers[] = { encoder.handle() };
  vkFreeCommandBuffers(
    handle_, transient_command_pools_[target_queue], 1u, command_buffers
  );
}

// ----------------------------------------------------------------------------

backend::Buffer Context::transientCreateBuffer(
  void const* host_data,
  size_t host_data_size,
  VkBufferUsageFlags2KHR usage,
  VmaMemoryUsage const memory_usage
) const {
  auto cmd = createTransientCommandEncoder(TargetQueue::Transfer);
  auto buffer = cmd.createBufferAndUpload(
    host_data, host_data_size, usage, memory_usage
  );
  finishTransientCommandEncoder(cmd);
  return buffer;
}

// ----------------------------------------------------------------------------

void Context::transientUploadBuffer(
  void const* host_data,
  size_t const host_data_size,
  backend::Buffer const& device_buffer,
  size_t const device_buffer_offset
) const {
  auto cmd = createTransientCommandEncoder(TargetQueue::Transfer);
  cmd.transferBufferToDevice(
    host_data,
    host_data_size,
    device_buffer,
    device_buffer_offset
  );
  finishTransientCommandEncoder(cmd);
}

// ----------------------------------------------------------------------------

void Context::transientCopyBuffer(
  backend::Buffer const& src,
  backend::Buffer const& dst,
  size_t const buffersize
) const {
  auto cmd = createTransientCommandEncoder(Context::TargetQueue::Transfer);
  cmd.copyBufferToBuffer(src, dst, buffersize); //
  finishTransientCommandEncoder(cmd);
}

// ----------------------------------------------------------------------------

void Context::transitionImages(
  std::span<backend::Image const> images,
  VkImageMemoryBarrier2 const& barrier
) const noexcept {
  auto cmd = createTransientCommandEncoder(TargetQueue::Transfer);
  cmd.transitionImages(images, barrier);
  finishTransientCommandEncoder(cmd);
}

// ----------------------------------------------------------------------------

void Context::transitionColorImages(
  std::span<backend::Image const> images,
  VkImageLayout const src_layout,
  VkImageLayout const dst_layout,
  uint32_t layer_count
) const noexcept {
  auto cmd = createTransientCommandEncoder(TargetQueue::Transfer);
  cmd.transitionColorImages(images, src_layout, dst_layout, layer_count);
  finishTransientCommandEncoder(cmd);
}

// ----------------------------------------------------------------------------

void Context::transientUploadImage(
  void const* host_data,
  size_t const host_data_size,
  backend::Image const& device_image,
  VkExtent3D const& extent
) const {
  auto cmd = createTransientCommandEncoder(TargetQueue::Transfer);

  auto staging = createStagingBuffer(
    host_data_size, host_data
  );

  VkImageLayout const src_layout = VK_IMAGE_LAYOUT_UNDEFINED;
  VkImageLayout const tmp_layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
  VkImageLayout const dst_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

  cmd.transitionColorImages({ device_image }, src_layout, tmp_layout);
  cmd.copyBufferToImage(staging, device_image, extent, tmp_layout);
  cmd.transitionColorImages({ device_image }, tmp_layout, dst_layout);

  finishTransientCommandEncoder(cmd);
  // clearStagingBuffers(); //
}

// ----------------------------------------------------------------------------

void Context::updateDescriptorSet(
  VkDescriptorSet const& descriptor_set,
  std::vector<DescriptorSetWriteEntry> const& entries
) const {
  if (entries.empty()) {
    return;
  }

  DescriptorSetWriteEntry::Result result{};
  vk_utils::TransformDescriptorSetWriteEntries(descriptor_set, entries, result);

  vkUpdateDescriptorSets(
    handle_,
    static_cast<uint32_t>(result.write_descriptor_sets.size()),
    result.write_descriptor_sets.data(),
    0u,
    nullptr
  );
}

/* -------------------------------------------------------------------------- */
/* -------------------------------------------------------------------------- */

void Context::initInstance(
  std::string_view app_name,
  std::vector<char const*> const& instance_extensions
) {
  std::vector<VkLayerProperties> available_instance_layers{};
  std::vector<VkExtensionProperties> available_instance_extensions{};

  uint32_t layerCount = 0;
  CHECK_VK(vkEnumerateInstanceLayerProperties(&layerCount, nullptr));
  available_instance_layers.resize(layerCount);
  CHECK_VK(vkEnumerateInstanceLayerProperties(
    &layerCount,
    available_instance_layers.data()
  ));

#ifndef NDEBUG
  auto hasLayer = [&](char const* layerName) {
    for (auto const& layer : available_instance_layers) {
      if (std::string(layer.layerName) == std::string(layerName)) {
        return true;
      }
    }
    return false;
  };
  if constexpr (kEnableDebugValidationLayer) {
    if (auto layername = "VK_LAYER_KHRONOS_validation"; hasLayer(layername)) {
      instance_layer_names_.push_back(layername);
    }
  }
#endif

  instance_extension_names_.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);

  VkDebugUtilsMessengerCreateInfoEXT debug_info{
    .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
    .messageSeverity = 0
                     | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT
#ifndef NDEBUG
                     | VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT
                     // | VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT
                     // | VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT
#endif
                     ,
    .messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT
                 | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT
                 | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT
                 ,
    .pfnUserCallback = vk_utils::VulkanDebugMessage,
    .pUserData = this,
  };

  // ------------------------------------------

  uint32_t extension_count{0u};
  vkEnumerateInstanceExtensionProperties(nullptr, &extension_count, nullptr);
  available_instance_extensions.resize(extension_count);
  vkEnumerateInstanceExtensionProperties(
    nullptr, &extension_count, available_instance_extensions.data()
  );

  // Add extensions requested by the application.
  instance_extension_names_.insert(
    instance_extension_names_.begin(),
    instance_extensions.begin(),
    instance_extensions.end()
  );

  VkApplicationInfo const application_info{
    .pApplicationName = app_name.data(), //
    .applicationVersion = VK_MAKE_VERSION(0, 1, 0),
    .pEngineName = "aer",
    .engineVersion = VK_MAKE_VERSION(0, 1, 0),
    .apiVersion = VK_API_VERSION_1_3,
  };

  VkInstanceCreateInfo const instance_create_info{
    .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
#ifndef NDEBUG
    .pNext = &debug_info,
#endif
    .pApplicationInfo = &application_info,
    .enabledLayerCount = static_cast<uint32_t>(instance_layer_names_.size()),
    .ppEnabledLayerNames = instance_layer_names_.data(),
    .enabledExtensionCount = static_cast<uint32_t>(instance_extension_names_.size()),
    .ppEnabledExtensionNames = instance_extension_names_.data(),
  };

  if (device_factory_) {
    CHECK_VK(device_factory_->createInstance(
      &instance_create_info, nullptr, &instance_
    ));
  } else {
    CHECK_VK(vkCreateInstance(&instance_create_info, nullptr, &instance_));
  }

  volkLoadInstance(instance_);

  // ------------------------------------------

  CHECK_VK(vkCreateDebugUtilsMessengerEXT(
    instance_, &debug_info, nullptr, &debug_utils_messenger_
  ));

#ifndef NDEBUG
  LOGD("Vulkan version requested: {}.{}.{}",
    VK_API_VERSION_MAJOR(application_info.apiVersion),
    VK_API_VERSION_MINOR(application_info.apiVersion),
    VK_API_VERSION_PATCH(application_info.apiVersion)
  );
  LOGD(" ");

  if (!available_instance_layers.empty()) {
    LOGD("Available Instance layers:");
    for (auto const& layer : available_instance_layers) {
      LOGD(" > {}", layer.layerName);
    }
    LOGD(" ");
  }

  if (!instance_extension_names_.empty()) {
    LOGD("Used Instance extensions:");
    for (auto const& name : instance_extension_names_) {
      LOGD(" > {}", name);
    }
    LOGD(" ");
  }
#endif
}

// ----------------------------------------------------------------------------

void Context::selectGPU() {
  if (device_factory_) {
    device_factory_->selectPhysicalDevice(instance_, &gpu_);
  } else {
    uint32_t gpu_count{0u};
    CHECK_VK( vkEnumeratePhysicalDevices(instance_, &gpu_count, nullptr) );
    if (0u == gpu_count) {
      LOG_FATAL("Vulkan: no GPUs were available.\n");
    }
    std::vector<VkPhysicalDevice> gpus(gpu_count);
    CHECK_VK( vkEnumeratePhysicalDevices(instance_, &gpu_count, gpus.data()) );

    /* Search for a discrete GPU. */
    uint32_t selected_index{0u};
    auto device_properties = VkPhysicalDeviceProperties2{
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2
    };
    for (uint32_t i = 0u; i < gpu_count; ++i) {
      vkGetPhysicalDeviceProperties2(gpus[i], &device_properties);
      if (VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU == device_properties.properties.deviceType) {
        selected_index = i;
        break;
      }
    }
    gpu_ = gpus[selected_index];
  }

  /* Retrieve differents GPU properties. */

  vkGetPhysicalDeviceProperties2(gpu_, &properties_.gpu2);
  vkGetPhysicalDeviceMemoryProperties2(gpu_, &properties_.memory2);

  uint32_t queue_family_count{0u};
  vkGetPhysicalDeviceQueueFamilyProperties2(gpu_, &queue_family_count, nullptr);

  properties_.queue_families2.resize(queue_family_count, {
    .sType = VK_STRUCTURE_TYPE_QUEUE_FAMILY_PROPERTIES_2
  });
  vkGetPhysicalDeviceQueueFamilyProperties2(
    gpu_, &queue_family_count, properties_.queue_families2.data()
  );

#ifndef NDEBUG
  auto& gpu_properties = properties_.gpu2.properties;
  LOGD("Selected Device:");
  LOGD(" - Device Name    : {}", gpu_properties.deviceName);
  LOGD(" - Driver version : {}.{}.{}",
    VK_API_VERSION_MAJOR(gpu_properties.driverVersion),
    VK_API_VERSION_MINOR(gpu_properties.driverVersion),
    VK_API_VERSION_PATCH(gpu_properties.driverVersion)
  );
  LOGD(" - API version    : {}.{}.{}",
    VK_API_VERSION_MAJOR(gpu_properties.apiVersion),
    VK_API_VERSION_MINOR(gpu_properties.apiVersion),
    VK_API_VERSION_PATCH(gpu_properties.apiVersion)
  );
  LOGD(" ");
#endif
}

// ----------------------------------------------------------------------------

bool Context::initDevice() {
  /* Retrieve availables device extensions. */
  uint32_t extension_count{0u};
  CHECK_VK(vkEnumerateDeviceExtensionProperties(
    gpu_, nullptr, &extension_count, nullptr
  ));
  available_device_extensions_.resize(extension_count);
  CHECK_VK(vkEnumerateDeviceExtensionProperties(
    gpu_, nullptr, &extension_count, available_device_extensions_.data()
  ));

#ifndef NDEBUG
  // for (auto const& prop : available_device_extensions_) {
  //   LOGI("{}", prop.extensionName);
  // }
#endif

  /* Vulkan GPU features. */
  {
    // Core in VK_VERSION_1_4

    add_device_feature(
      VK_EXT_INDEX_TYPE_UINT8_EXTENSION_NAME,
      features_.index_type_uint8,
      VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_INDEX_TYPE_UINT8_FEATURES_EXT
    );

    add_device_feature(
      VK_KHR_MAINTENANCE_5_EXTENSION_NAME,
      features_.maintenance5,
      VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_5_FEATURES_KHR
    );

    add_device_feature(
      VK_KHR_MAINTENANCE_6_EXTENSION_NAME,
      features_.maintenance6,
      VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_6_FEATURES_KHR
    );

    // Non core

    add_device_feature(
      VK_EXT_EXTENDED_DYNAMIC_STATE_3_EXTENSION_NAME,
      features_.extended_dynamic_state3,
      VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_3_FEATURES_EXT
    );

    add_device_feature(
      VK_EXT_VERTEX_INPUT_DYNAMIC_STATE_EXTENSION_NAME,
      features_.vertex_input_dynamic_state,
      VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_INPUT_DYNAMIC_STATE_FEATURES_EXT
    );

    add_device_feature(
      VK_EXT_IMAGE_VIEW_MIN_LOD_EXTENSION_NAME,
      features_.image_view_min_lod,
      VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_VIEW_MIN_LOD_FEATURES_EXT
    );

    add_device_feature(
      VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME,
      features_.acceleration_structure,
      VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR
    );

    // add_device_feature(
    //   VK_EXT_DESCRIPTOR_BUFFER_EXTENSION_NAME,
    //   features_.descriptor_buffer_features,
    //   VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_BUFFER_FEATURES_EXT
    // );

    // Desktop only.
#if !defined(ANDROID)
    add_device_feature(
      VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME,
      features_.ray_tracing_pipeline,
      VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR
    );
#endif

    // Android only.
#if defined(ANDROID)
    device_extension_names_.insert(
      VK_ANDROID_EXTERNAL_MEMORY_ANDROID_HARDWARE_BUFFER_EXTENSION_NAME
    );
    features_.v11.samplerYcbcrConversion = VK_TRUE;
#endif

    // XR only.
    if (has_xr()) {
      add_device_feature(
        VK_EXT_FRAGMENT_DENSITY_MAP_EXTENSION_NAME,
        features_.fragment_density_map,
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_FEATURES_EXT
      );

      add_device_feature(
        VK_EXT_FRAGMENT_DENSITY_MAP_2_EXTENSION_NAME,
        features_.fragment_density_map2,
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_2_FEATURES_EXT
      );
    }

    vk_utils::PushNextVKStruct(&features_.base, &features_.v11);
    vk_utils::PushNextVKStruct(&features_.base, &features_.v12);
    vk_utils::PushNextVKStruct(&features_.base, &features_.v13);
    vkGetPhysicalDeviceFeatures2(gpu_, &features_.base);

    /* Check features. */
    if (has_xr()) {
      LOG_CHECK(features_.v11.multiview && "Multiview required (Vulkan 1.1 core)");

      device_factory_->onFragmentDensityMapSupport(
        features_.fragment_density_map.fragmentDensityMap == VK_TRUE
      );
    }

#if defined(ANDROID)
    LOG_CHECK(features_.v11.samplerYcbcrConversion);
#endif

    // LOG_CHECK(features_.v12.shaderFloat16);
    LOG_CHECK(features_.v12.descriptorIndexing);
    LOG_CHECK(features_.v12.shaderSampledImageArrayNonUniformIndexing);
    LOG_CHECK(features_.v12.shaderStorageBufferArrayNonUniformIndexing);
    LOG_CHECK(features_.v12.descriptorBindingPartiallyBound);
    LOG_CHECK(features_.v12.descriptorBindingSampledImageUpdateAfterBind);
    LOG_CHECK(features_.v12.descriptorBindingStorageBufferUpdateAfterBind);
    LOG_CHECK(features_.v12.runtimeDescriptorArray);
    LOG_CHECK(features_.v12.scalarBlockLayout);
    LOG_CHECK(features_.v12.timelineSemaphore && "Timeline semaphore required (Vulkan 1.2 core)");
    LOG_CHECK(features_.v12.bufferDeviceAddress && "Buffer device address required (Vulkan 1.2 core)");

    // LOG_CHECK(features_.v12.vulkanMemoryModel
    //   && "Vulkan Memory Model required for cross-workgroup BDA atomics.");
    // LOG_CHECK(features_.v12.vulkanMemoryModelDeviceScope
    //   && "Vulkan Memory Model Device scope required.");

    LOG_CHECK(features_.v13.synchronization2 && "Synchronization2 required (Vulkan 1.3 core)");
    LOG_CHECK(features_.v13.dynamicRendering && "Dynamic Rendering required (Vulkan 1.3 core)");
    LOG_CHECK(features_.v13.maintenance4 && "Maintenance4 required (Vulkan 1.3 core)");
    LOG_CHECK(features_.v13.subgroupSizeControl && "Subgroup Size Control required (Vulkan 1.3 core)");

#if !defined(ANDROID)
    {
      auto const& props = subgroup_size_control_properties();
      LOG_CHECK(
        "Subgroup Size Control: unsupported subgroup size required for Compute Shaders."
        && (props.requiredSubgroupSizeStages & VK_SHADER_STAGE_COMPUTE_BIT)
        && (props.minSubgroupSize <= kRequiredSubgroupSize)
        && (props.maxSubgroupSize >= kRequiredSubgroupSize)
      );
    }
#endif

  }


  // --------------------

  /* Find specific Queues Family */
  std::array<float, 3u> constexpr priorities{
    1.0f,     // MAIN Queue        (Graphics, Transfer, Compute)
    0.75f,    // TRANSFERT Queue   (Transfer)
    0.75f,    // COMPUTE Queue     (Compute)
  };
  std::vector<std::pair<backend::Queue*, VkQueueFlags>> const queues{
    { &queues_[TargetQueue::Main],      VK_QUEUE_GRAPHICS_BIT
                                      | VK_QUEUE_TRANSFER_BIT
                                      | VK_QUEUE_COMPUTE_BIT  },
    { &queues_[TargetQueue::Transfer],  VK_QUEUE_TRANSFER_BIT },
    { &queues_[TargetQueue::Compute],   VK_QUEUE_COMPUTE_BIT  },
  };

  std::vector<VkDeviceQueueCreateInfo> queue_create_infos{};
  std::vector<std::vector<float>> queue_priorities{};
  {
    uint32_t const queue_family_count{
      static_cast<uint32_t>(properties_.queue_families2.size())
    };

    std::vector<VkDeviceQueueCreateInfo> queue_infos(queue_family_count, {
      .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
      .queueCount = 0u,
    });

    queue_priorities.resize(queue_family_count, {});
    for (auto &queue_priority : queue_priorities) {
      queue_priority.reserve(queues.size());
    }

    for (size_t j = 0u; j < queues.size(); ++j) {
      auto& pair = queues[j];
      bool queue_found = false;

      for (uint32_t i = 0u; i < queue_family_count; ++i) {
        auto const& queue_family_props = properties_.queue_families2[i].queueFamilyProperties;
        auto const& queue_flags = queue_family_props.queueFlags;

        bool const has_flags = (pair.second == (queue_flags & pair.second));

        if (has_flags && (queue_infos[i].queueCount < queue_family_props.queueCount)) {
          pair.first->family_index = i;
          pair.first->queue_index = queue_infos[i].queueCount;

          queue_priorities[i].push_back(priorities[j]);

          queue_infos[i].queueFamilyIndex = i;
          queue_infos[i].pQueuePriorities = queue_priorities[i].data();
          queue_infos[i].queueCount += 1u;

          queue_found = true;

          // LOGI("{} {} {}", i, priorities[j], queue_infos[i].queueCount);
          break;
        }
      }

      // When secondary queue are not found, use the main one instead.
      // (could have issue if used concurrently)
      if (!queue_found && (j > 0)) {
        pair.first->family_index = queues[0].first->family_index;
        pair.first->queue_index = queues[0].first->queue_index;
      }

      if (UINT32_MAX == pair.first->family_index) {
        LOGE("Could not find a queue family with the requested support {:08x}.", pair.second);
        return false;
      }
    }

    for (auto const& queue_info : queue_infos) {
      if (queue_info.queueCount > 0u) {
        queue_create_infos.push_back(queue_info);
      }
    }
  }

  /* Create logical device. */
  {
    // Convert the internal device extenstions set to a buffer.
    std::vector<const char*> extension_names{};
    extension_names.insert(
      extension_names.end(),
      device_extension_names_.cbegin(),
      device_extension_names_.cend()
    );

    VkDeviceCreateInfo const device_info{
      .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
      .pNext = &features_.base,
      .queueCreateInfoCount = static_cast<uint32_t>(queue_create_infos.size()),
      .pQueueCreateInfos = queue_create_infos.data(),
      .enabledExtensionCount = static_cast<uint32_t>(extension_names.size()),
      .ppEnabledExtensionNames = extension_names.data(),
      .pEnabledFeatures = nullptr,
    };

    if (device_factory_) {
      CHECK_VK(device_factory_->createDevice(gpu_, &device_info, nullptr, &handle_));
    } else {
      CHECK_VK(vkCreateDevice(gpu_, &device_info, nullptr, &handle_));
    }
  }

  /* Load device extensions. */
  volkLoadDevice(handle_);

  /* Use aliases without suffixes. */
  {
    auto bind_func{ [](auto & f1, auto & f2) { if (!f1) { f1 = f2; } } };
    bind_func(        vkWaitSemaphores, vkWaitSemaphoresKHR);
    bind_func(   vkCmdPipelineBarrier2, vkCmdPipelineBarrier2KHR);
    bind_func(          vkQueueSubmit2, vkQueueSubmit2KHR);
    bind_func(     vkCmdBeginRendering, vkCmdBeginRenderingKHR);
    bind_func(       vkCmdEndRendering, vkCmdEndRenderingKHR);
    bind_func( vkCmdBindVertexBuffers2, vkCmdBindVertexBuffers2EXT);
    bind_func(vkGetBufferDeviceAddress, vkGetBufferDeviceAddressKHR);
    bind_func(vkCmdBindDescriptorSets2, vkCmdBindDescriptorSets2KHR);
    bind_func(  vkCmdPushDescriptorSet, vkCmdPushDescriptorSetKHR);
    bind_func(     vkCmdBeginRendering, vkCmdBeginRenderingKHR);
    bind_func(     vkCmdPushConstants2, vkCmdPushConstants2KHR);
    bind_func(vkCmdSetPrimitiveTopology, vkCmdSetPrimitiveTopologyEXT);
    bind_func(        vkCmdSetCullMode, vkCmdSetCullModeEXT);
  }

  /* Retrieved requested queues. */
  for (auto& pair : queues) {
    auto *queue = pair.first;
    vkGetDeviceQueue(
      handle_, queue->family_index, queue->queue_index, &queue->handle
    );
  }

  if (device_factory_) {
    auto const& Q = queues_[TargetQueue::Main]; //
    device_factory_->onQueueBound(Q.family_index, Q.queue_index);
  }

#ifndef NDEBUG
  LOGD("Used Device Extensions:");
  for (auto const& name : device_extension_names_) {
    LOGD(" > {}", name);
  }
  LOGD(" ");

  setDebugObjectName(queues_[TargetQueue::Main].handle,     "Queue::Main");
  setDebugObjectName(queues_[TargetQueue::Transfer].handle, "Queue::Transfer");
  setDebugObjectName(queues_[TargetQueue::Compute].handle,  "Queue::Compute");
#endif

  return true;
}

/* -------------------------------------------------------------------------- */
