#include <set>
#include <filesystem>

#include "aer/renderer/render_context.h"

#include "aer/core/utils.h"
#include "aer/platform/file_reader.h"
#include "aer/gpu/swapchain_interface.h"  //
#include "aer/assets/types/image_data.h"      // ~

/* -------------------------------------------------------------------------- */

namespace {

char const* kDefaulShaderEntryPoint{ "main" }; //

VkShaderModule CreateShaderModule(
  VkDevice device,
  char const* shader_directory,
  char const* shader_name
) {
  /*
   * Note:
   * Since maintenance5, shader module creation can be bypassed if
   * VkShaderModuleCreateInfo is passed to the VkPipelineShaderStageCreateInfo.
   *
   * https://registry.khronos.org/vulkan/specs/latest/html/vkspec.html#VkShaderModule
   */

  namespace fs = std::filesystem;
  fs::path spirv_path = (fs::path(shader_directory).empty()
    ? fs::path(shader_name)
    : fs::path(shader_directory) / std::string(shader_name))
    .concat(".spv");

  std::vector<uint8_t> bytes;
  if (!::FileReader::Read(spirv_path.string(), bytes)) {
    LOG_FATAL("The spirv shader \"{}\" could not be found.\n", spirv_path.string());
    return {};
  }

  return vk_utils::CreateShaderModuleFromBytes(device, bytes, shader_name);
}

} // namespace ""

/* -------------------------------------------------------------------------- */

bool RenderContext::init(
  Settings const& settings,
  std::string_view app_name,
  std::vector<char const*> const& instance_extensions,
  gpu::DeviceFactory *device_factory
) {
  if (!Context::init(app_name, instance_extensions, device_factory)) {
    return false;
  }

  LOGD("-- RenderContext --");

  settings_ = settings;
  settings_.sample_count = static_cast<VkSampleCountFlagBits>(
    static_cast<VkSampleCountFlags>(settings_.sample_count) & sample_counts()
  );

  // (a bit hacky)
  default_view_mask_ = has_xr() ? 0b11u : 0u; //

  /* Create the shared pipeline cache. */
  LOGD(" > PipelineCacheInfo");
  {
    VkPipelineCacheCreateInfo const cache_info{
      .sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO,
      .initialDataSize = 0u,
      .pInitialData = nullptr,
    };
    CHECK_VK(vkCreatePipelineCache(
      device(),
      &cache_info,
      nullptr,
      &pipeline_cache_
    ));
  }

  // Handle the app samplers.
  sampler_pool_.init(device());

  // Handle Descriptor Set allocation through the framework.
  LOGD(" > Descriptor Registry");
  descriptor_set_registry_.init(*this, kMaxDescriptorPoolSets);

  return true;
}

// ----------------------------------------------------------------------------

void RenderContext::release() {
  if (device() == VK_NULL_HANDLE) {
    return;
  }

  sampler_pool_.release();
  descriptor_set_registry_.release();
  vkDestroyPipelineCache(device(), pipeline_cache_, nullptr);

  Context::release();
}

// ----------------------------------------------------------------------------

FrameResourcesBuffer RenderContext::createFrameResources(
  SwapchainInterface const& swapchain,
  RenderTarget::Descriptor const rt_desc
) const {
  auto const frame_count = swapchain.image_count();
  LOG_CHECK( frame_count > 0u );

  FrameResourcesBuffer frames(frame_count);

  /* Initialize per-frame command buffers. */
  auto const command_pool_create_info = VkCommandPoolCreateInfo{
    .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
    .queueFamilyIndex = queue(Context::TargetQueue::Main).family_index,
  };

  for (size_t i = 0; i < frames.size(); ++i) {
    auto &frame = frames[i];

    CHECK_VK(vkCreateCommandPool(
      device(), &command_pool_create_info, nullptr, &frame.command_pool
    ));
    auto const cb_alloc_info = VkCommandBufferAllocateInfo{
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
      .commandPool = frame.command_pool,
      .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
      .commandBufferCount = 1u,
    };
    CHECK_VK(vkAllocateCommandBuffers(
      device(), &cb_alloc_info, &frame.command_buffer
    ));

    auto desc = rt_desc;
    desc.debug_prefix += std::to_string(i);
    frames[i].set_rt_descriptor(desc);
  }

  /* Setup per-frame image buffers. */
  resizeFrameResources(swapchain.surface_size(), frames);

  return frames;
}

// ----------------------------------------------------------------------------

void RenderContext::resizeFrameResources(
  VkExtent2D const& surface_size,
  FrameResourcesBuffer& frame_resources
) const {
  if (frame_resources[0].main_rt != nullptr) [[likely]] {
    for (auto &frame : frame_resources) {
      frame.main_rt->resize(surface_size.width, surface_size.height);
    }
  } else {
    for (auto &frame : frame_resources) {
      frame.main_rt = createRenderTarget(frame.rt_descriptor());
    }
  }
}

// ----------------------------------------------------------------------------

void RenderContext::releaseFrameResources(FrameResourcesBuffer& frame_resources) {
  for (auto & frame : frame_resources) {
    if (frame.command_pool != VK_NULL_HANDLE) {
      if (frame.command_buffer != VK_NULL_HANDLE) {
        freeCommandBuffer(frame.command_pool, frame.command_buffer);
        frame.command_buffer = VK_NULL_HANDLE;
      }
      destroyCommandPool(frame.command_pool);
      frame.command_pool = VK_NULL_HANDLE;
    }
    if (frame.main_rt) {
      frame.main_rt->release();
    }
  }
}

// ----------------------------------------------------------------------------

std::unique_ptr<RenderTarget> RenderContext::createRenderTarget() const {
  return std::unique_ptr<RenderTarget>(new RenderTarget(*this));
}

// ----------------------------------------------------------------------------

std::unique_ptr<RenderTarget> RenderContext::createRenderTarget(
  RenderTarget::Descriptor const& desc
) const {
  if (auto rt = createRenderTarget(); rt) {
    rt->setup(desc);
    return rt;
  }
  return nullptr;
}

// ----------------------------------------------------------------------------

RenderTarget::Descriptor RenderContext::defaultRenderTargetDescriptor() const {
  auto desc = RenderTarget::Descriptor{
    .colors = {
      {
        .format = default_color_format(),
        .clear_value = {0.0f, 0.0f, 0.0f, 0.0f},
      },
    },
    .depth_stencil = {
      .format = default_depth_stencil_format(),
      .clear_value = {1u, 0.0f},
    },
    .size = default_surface_size(),
    .array_size = 1u,
    .sample_count = VK_SAMPLE_COUNT_1_BIT, //
  };
  if (default_view_mask_ > 1) {
    desc.array_size = utils::CountBits(default_view_mask_);
  }
  return desc;
}

// ----------------------------------------------------------------------------

std::unique_ptr<RenderTarget> RenderContext::createDefaultRenderTarget() const {
  return createRenderTarget(defaultRenderTargetDescriptor());
}

// ----------------------------------------------------------------------------

gpu::ShaderModule RenderContext::createShaderModule(
  std::string_view directory,
  std::string_view shader_name
) const {
  return {
    .handle = ::CreateShaderModule(
      device(),
      directory.data(),
      shader_name.data()
    ),
    .basename = utils::ExtractBasename(shader_name, true),
  };
}

// ----------------------------------------------------------------------------

std::vector<gpu::ShaderModule> RenderContext::createShaderModules(
  std::string_view directory,
  std::vector<std::string_view> const& shader_names
) const {
  std::vector<gpu::ShaderModule> shaders{};
  shaders.reserve(shader_names.size());
  for (auto name : shader_names) {
    shaders.push_back(createShaderModule(directory, name));
  }
  return shaders;
}

// ----------------------------------------------------------------------------

gpu::ShaderModule RenderContext::createShaderModule(std::string_view filepath) const {
  return createShaderModule("", filepath); //
}

// ----------------------------------------------------------------------------

std::vector<gpu::ShaderModule> RenderContext::createShaderModules(
  std::vector<std::string_view> const& filepaths
) const {
  return createShaderModules("", filepaths); //
}

// ----------------------------------------------------------------------------

void RenderContext::destroyPipelineLayout(VkPipelineLayout layout) const {
  vkDestroyPipelineLayout(device(), layout, nullptr);
}

// ----------------------------------------------------------------------------

VkPipelineLayout RenderContext::createPipelineLayout(
  PipelineLayoutDescriptor_t const& params
) const {
  for (size_t i = 1u; i < params.pushConstantRanges.size(); ++i) {
    if (params.pushConstantRanges[i].offset == 0u) {
      LOGW("[Warning] 'createPipelineLayout' has constant ranges with no offsets.");
      break;
    }
  }

  VkPipelineLayoutCreateInfo const pipeline_layout_create_info{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
    .setLayoutCount = static_cast<uint32_t>(params.setLayouts.size()),
    .pSetLayouts = params.setLayouts.data(),
    .pushConstantRangeCount = static_cast<uint32_t>(params.pushConstantRanges.size()),
    .pPushConstantRanges = params.pushConstantRanges.data(),
  };
  VkPipelineLayout pipeline_layout;
  CHECK_VK(vkCreatePipelineLayout(
    device(),
    &pipeline_layout_create_info,
    nullptr,
    &pipeline_layout
  ));
  return pipeline_layout;
}

// ----------------------------------------------------------------------------

VkGraphicsPipelineCreateInfo RenderContext::buildGraphicsPipelineCreateInfo(
  GraphicsPipelineCreateInfoData_t &data,
  VkPipelineLayout pipeline_layout,
  GraphicsPipelineDescriptor_t const& desc
) const {
  LOG_CHECK( desc.vertex.module != VK_NULL_HANDLE );
  LOG_CHECK( desc.fragment.module != VK_NULL_HANDLE );

  if (desc.fragment.targets.empty()) {
    LOGW("Fragment targets were not specified for a graphic pipeline.");
  }

  bool const useDynamicRendering{desc.renderPass == VK_NULL_HANDLE};

  data = {};

  /* Pipeline Create flags */
  if (is_foveated_rendering_supported()) //
  {
    data.flags |= VK_PIPELINE_CREATE_RENDERING_FRAGMENT_DENSITY_MAP_ATTACHMENT_BIT_EXT;
    LOGD("Graphics pipeline created with VK_PIPELINE_CREATE_RENDERING_FRAGMENT_DENSITY_MAP_ATTACHMENT_BIT_EXT");
  }

  // Default color blend attachment.
  data.color_blend_attachments = {
    {
      .blendEnable = VK_FALSE,
      .srcColorBlendFactor = VK_BLEND_FACTOR_ZERO,
      .dstColorBlendFactor = VK_BLEND_FACTOR_ZERO,
      .colorBlendOp = VK_BLEND_OP_ADD,
      .srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO,
      .dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO,
      .alphaBlendOp = VK_BLEND_OP_ADD,

      .colorWriteMask = VK_COLOR_COMPONENT_R_BIT
                      | VK_COLOR_COMPONENT_G_BIT
                      | VK_COLOR_COMPONENT_B_BIT
                      | VK_COLOR_COMPONENT_A_BIT
                      ,
    }
  };

  /* Dynamic Rendering. */
  if (useDynamicRendering)
  {
    data.color_attachments.resize(desc.fragment.targets.size());
    data.color_blend_attachments.resize(
      data.color_attachments.size(),
      data.color_blend_attachments[0u]
    );

    /* (~) If no depth format is setup, use the default one. */
    VkFormat const depthFormat{
      (desc.depthStencil.format != VK_FORMAT_UNDEFINED) ? desc.depthStencil.format
                                                        : default_depth_stencil_format()
    };
    VkFormat const stencilFormat{
      vk_utils::IsValidStencilFormat(depthFormat) ? depthFormat
                                                  : VK_FORMAT_UNDEFINED
    };

    /* By default we will always use the viewMask of the swapchain. */
    uint32_t const viewMask{
      desc.offscreenSingleView ? 0b0u : default_view_mask()
    };

    for (size_t i = 0; i < data.color_attachments.size(); ++i) {
      auto const& target = desc.fragment.targets[i];

      /* (~) If no color format is setup, use the default one. */
      VkFormat const colorFormat{
        (target.format != VK_FORMAT_UNDEFINED) ? target.format
                                               : default_color_format()
      };

      data.color_attachments[i] = colorFormat;
      data.color_blend_attachments[i] = {
        .blendEnable         = target.blend.enable,
        .srcColorBlendFactor = target.blend.color.srcFactor,
        .dstColorBlendFactor = target.blend.color.dstFactor,
        .colorBlendOp        = target.blend.color.operation,
        .srcAlphaBlendFactor = target.blend.alpha.srcFactor,
        .dstAlphaBlendFactor = target.blend.alpha.dstFactor,
        .alphaBlendOp        = target.blend.alpha.operation,
        .colorWriteMask      = target.writeMask,
      };
    }

    data.rendering = {
      .sType                    = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
      .pNext                    = nullptr,
      .viewMask                 = viewMask,
      .colorAttachmentCount     = static_cast<uint32_t>(data.color_attachments.size()),
      .pColorAttachmentFormats  = data.color_attachments.data(),
      .depthAttachmentFormat    = depthFormat,
      .stencilAttachmentFormat  = stencilFormat,
    };
  }

  /* Shaders stages */
  auto getShaderEntryPoint{[](std::string const& entryPoint) -> char const* {
    return entryPoint.empty() ? kDefaulShaderEntryPoint : entryPoint.c_str();
  }};

  data.shader_stages = {
    // VERTEX
    {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
      .flags = 0,
      .stage = VK_SHADER_STAGE_VERTEX_BIT,
      .module = desc.vertex.module,
      .pName = getShaderEntryPoint(desc.vertex.entryPoint),
    },
    // FRAGMENT
    {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
      .flags = 0,
      .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
      .module = desc.fragment.module,
      .pName = getShaderEntryPoint(desc.fragment.entryPoint),
    }
  };

  /* Shader specializations */
  {
    auto& specializations = data.specializations;
    auto& shader_stages   = data.shader_stages;

    specializations.resize(shader_stages.size());
    shader_stages[0].pSpecializationInfo = specializations[0].info(
      desc.vertex.specializationConstants
    );
    shader_stages[1].pSpecializationInfo = specializations[1].info(
      desc.fragment.specializationConstants
    );
  }

  /* Vertex Input */
  {
    uint32_t binding = 0u;
    for (auto const& buffer : desc.vertex.buffers) {
      data.vertex_bindings.push_back({
        .binding = binding,
        .stride = buffer.stride,
        .inputRate = buffer.inputRate,
      });
      for (auto attrib : buffer.attributes) {
        attrib.binding = binding;
        data.vertex_attributes.push_back(attrib);
      }
      ++binding;
    }

    data.vertex_input = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
      .vertexBindingDescriptionCount   = static_cast<uint32_t>(data.vertex_bindings.size()),
      .pVertexBindingDescriptions      = data.vertex_bindings.data(),
      .vertexAttributeDescriptionCount = static_cast<uint32_t>(data.vertex_attributes.size()),
      .pVertexAttributeDescriptions    = data.vertex_attributes.data(),
    };
  }

  /* Input Assembly */
  data.input_assembly = {
    .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
    .topology = desc.primitive.topology,
    .primitiveRestartEnable = VK_FALSE,
  };

  /* Tessellation */
  data.tessellation = {
    .sType = VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_STATE_CREATE_INFO,
  };

  /* Viewport Scissor */
  data.viewport = {
    .sType          = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
    // Viewport and Scissor are set as dynamic, but without VK_EXT_extended_dynamic_state
    // we need to specify the number for each one.
    .viewportCount  = 1u,
    .scissorCount   = 1u,
  };

  /* Rasterization */
  data.rasterization = {
    .sType                    = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
    .depthClampEnable         = VK_FALSE,
    .rasterizerDiscardEnable  = VK_FALSE,
    .polygonMode              = desc.primitive.polygonMode,
    .cullMode                 = desc.primitive.cullMode,
    .frontFace                = desc.primitive.frontFace,
    .lineWidth                = 1.0f, //
  };

  /* Multisampling */
  auto const sampleCount = (desc.multisample.sampleCount != 0) ? desc.multisample.sampleCount
                                                               : default_sample_count()
                                                               ;
  data.multisample = {
    .sType                  = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
    .rasterizationSamples   = sampleCount, //
    .sampleShadingEnable    = VK_FALSE,
    .minSampleShading       = 0.0f,
    .pSampleMask            = nullptr,
    .alphaToCoverageEnable  = VK_FALSE,
    .alphaToOneEnable       = VK_FALSE,
  };

  /* Depth Stencil */
  data.depth_stencil = {
    .sType                  = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
    .depthTestEnable        = desc.depthStencil.depthTestEnable,
    .depthWriteEnable       = desc.depthStencil.depthWriteEnable,
    .depthCompareOp         = desc.depthStencil.depthCompareOp,
    .depthBoundsTestEnable  = VK_FALSE, //
    .stencilTestEnable      = desc.depthStencil.stencilTestEnable,
    .front                  = desc.depthStencil.stencilFront,
    .back                   = desc.depthStencil.stencilBack,
  };

  /* Color Blend */
  data.color_blend = {
    .sType            = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
    .logicOpEnable    = VK_FALSE,
    .logicOp          = VK_LOGIC_OP_COPY,
    .attachmentCount  = static_cast<uint32_t>(data.color_blend_attachments.size()),
    .pAttachments     = data.color_blend_attachments.data(),
    .blendConstants   = { 0.0f, 0.0f, 0.0f, 0.0f },
  };

  /* Dynamic states */
  {
    // Default states.
    data.dynamic_states = {
      VK_DYNAMIC_STATE_VIEWPORT,
      VK_DYNAMIC_STATE_SCISSOR,

      // VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK,
      // VK_DYNAMIC_STATE_STENCIL_WRITE_MASK,
      // VK_DYNAMIC_STATE_STENCIL_REFERENCE,

      // VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE_EXT,
      // VK_DYNAMIC_STATE_STENCIL_OP_EXT,

      // VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE_EXT,
      // VK_DYNAMIC_STATE_COLOR_WRITE_MASK_EXT,

      // VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY_EXT,
      // VK_DYNAMIC_STATE_CULL_MODE_EXT,

      // VK_DYNAMIC_STATE_RASTERIZATION_SAMPLES_EXT,
    };

    // User defined states.
    data.dynamic_states.insert(
      data.dynamic_states.end(), desc.dynamicStates.cbegin(), desc.dynamicStates.cend()
    );

    // Remove dupplicates.
    std::set<VkDynamicState> s(data.dynamic_states.begin(), data.dynamic_states.end());
    data.dynamic_states.assign(s.begin(), s.end());

    data.dynamic = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
      .dynamicStateCount = static_cast<uint32_t>(data.dynamic_states.size()),
      .pDynamicStates = data.dynamic_states.data(),
    };
  }

  auto create_info = VkGraphicsPipelineCreateInfo{
    .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
    .flags                = data.flags,
    .stageCount           = static_cast<uint32_t>(data.shader_stages.size()),
    .pStages              = data.shader_stages.data(),
    .pVertexInputState    = &data.vertex_input,
    .pInputAssemblyState  = &data.input_assembly,
    .pTessellationState   = &data.tessellation,
    .pViewportState       = &data.viewport,
    .pRasterizationState  = &data.rasterization,
    .pMultisampleState    = &data.multisample,
    .pDepthStencilState   = &data.depth_stencil,
    .pColorBlendState     = &data.color_blend,
    .pDynamicState        = &data.dynamic,
    .layout               = pipeline_layout,
    .renderPass           = desc.renderPass,
    .subpass              = 0u,
    .basePipelineHandle   = VK_NULL_HANDLE,
    .basePipelineIndex    = -1,
  };

  if (useDynamicRendering) [[likely]] {
    create_info.pNext      = &data.rendering;
    create_info.renderPass = VK_NULL_HANDLE;
  }

  return create_info;
}

// ----------------------------------------------------------------------------

void RenderContext::createGraphicsPipelines(
  VkPipelineLayout pipeline_layout,
  std::vector<GraphicsPipelineDescriptor_t> const& descs,
  std::vector<Pipeline> *out_pipelines
) const {
  LOG_CHECK( out_pipelines != nullptr && !out_pipelines->empty() );
  LOG_CHECK( pipeline_layout != VK_NULL_HANDLE );
  LOG_CHECK( !descs.empty() );

  /// When batching pipelines, most underlying data will not changes, so
  /// we could improve setupping by changing only those needed (like
  /// color_blend_attachments).
  std::vector<GraphicsPipelineCreateInfoData_t> datas(descs.size());

  std::vector<VkGraphicsPipelineCreateInfo> create_infos(descs.size());
  for (size_t i = 0; i < descs.size(); ++i) {
    create_infos[i] = buildGraphicsPipelineCreateInfo(
      datas[i],
      pipeline_layout,
      descs[i]
    );
    create_infos[i].flags |= VK_PIPELINE_CREATE_DERIVATIVE_BIT;
    create_infos[i].basePipelineIndex = 0;
  }
  if (!create_infos.empty()) {
    create_infos[0].flags &= ~VK_PIPELINE_CREATE_DERIVATIVE_BIT;
    create_infos[0].flags |= VK_PIPELINE_CREATE_ALLOW_DERIVATIVES_BIT;
    create_infos[0].basePipelineIndex = -1;
  }

  std::vector<VkPipeline> pipelines(create_infos.size());
  CHECK_VK(vkCreateGraphicsPipelines(
    device(),
    pipeline_cache_,
    create_infos.size(),
    create_infos.data(),
    nullptr,
    pipelines.data()
  ));

  for (size_t i = 0; i < create_infos.size(); ++i) {
    (*out_pipelines)[i] = Pipeline(
      pipeline_layout,
      pipelines[i],
      VK_PIPELINE_BIND_POINT_GRAPHICS
    );
    vk_utils::SetDebugObjectName(
      device(),
      pipelines[i],
      "GraphicsPipeline::NoName_" + std::to_string(i)
    );
  }
}

// ----------------------------------------------------------------------------

Pipeline RenderContext::createGraphicsPipeline(
  VkPipelineLayout pipeline_layout,
  GraphicsPipelineDescriptor_t const& desc
) const {
  LOG_CHECK( pipeline_layout != VK_NULL_HANDLE );

  GraphicsPipelineCreateInfoData_t data{};
  auto const create_info = buildGraphicsPipelineCreateInfo(
    data, pipeline_layout, desc
  );

  VkPipeline pipeline{};
  CHECK_VK(vkCreateGraphicsPipelines(
    device(), pipeline_cache_, 1u, &create_info, nullptr, &pipeline
  ));
  return Pipeline(pipeline_layout, pipeline, VK_PIPELINE_BIND_POINT_GRAPHICS);
}

// ----------------------------------------------------------------------------

Pipeline RenderContext::createGraphicsPipeline(
  PipelineLayoutDescriptor_t const& layout_desc,
  GraphicsPipelineDescriptor_t const& desc
) const {
  auto pipeline = createGraphicsPipeline(
    createPipelineLayout(layout_desc),
    desc
  );
  pipeline.use_internal_layout_ = true;
  return pipeline;
}

// ----------------------------------------------------------------------------

Pipeline RenderContext::createGraphicsPipeline(
  GraphicsPipelineDescriptor_t const& desc
) const {
  return createGraphicsPipeline(
    PipelineLayoutDescriptor_t(),
    desc
  );
}

// ----------------------------------------------------------------------------

void RenderContext::createComputePipelines(
  VkPipelineLayout pipeline_layout,
  ShaderStageDescriptors const& shader_stage_descriptors,
  Pipeline *pipelines
) const {
  LOG_CHECK(pipelines != nullptr);

  auto pipeline_infos = std::vector<VkComputePipelineCreateInfo>(
    shader_stage_descriptors.size(),
    {
      .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
      .stage = {
        .sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
        .pNext  = nullptr,
        .stage  = VK_SHADER_STAGE_COMPUTE_BIT,
        .module = VK_NULL_HANDLE,
        .pName  = nullptr,
      },
      .layout = pipeline_layout,
    }
  );
  auto required_size_infos = std::vector<VkPipelineShaderStageRequiredSubgroupSizeCreateInfo>(
    shader_stage_descriptors.size(),
    {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO,
      .pNext = nullptr,
      .requiredSubgroupSize = Context::kRequiredSubgroupSize,
    }
  );

  VkPipelineShaderStageRequiredSubgroupSizeCreateInfo *required_size_infos_ptr = nullptr;

  for (size_t i = 0; i < shader_stage_descriptors.size(); ++i) {
    auto const& desc = shader_stage_descriptors[i];
    auto const& name = desc.entryPoint;
    auto &stage = pipeline_infos[i].stage;

#if !defined(ANDROID)
    required_size_infos_ptr = &required_size_infos[i];
#endif

    stage.module  = desc.shader.handle;
    stage.pNext   = required_size_infos_ptr;
    stage.pName   = name.empty() ? kDefaulShaderEntryPoint : name.c_str();
  }

  auto out_pipelines = std::vector<VkPipeline>(shader_stage_descriptors.size());

  CHECK_VK(vkCreateComputePipelines(
    device(),
    pipeline_cache_,
    static_cast<uint32_t>(pipeline_infos.size()),
    pipeline_infos.data(),
    nullptr,
    out_pipelines.data()
  ));

  for (size_t i = 0; i < out_pipelines.size(); ++i) {
    pipelines[i] = Pipeline(
      pipeline_layout, out_pipelines[i], VK_PIPELINE_BIND_POINT_COMPUTE
    );
    auto const& desc = shader_stage_descriptors[i];
    setDebugObjectName(out_pipelines[i],
      "ComputePipeline::" + desc.shader.basename + "::" + desc.entryPoint
    );
  }
}

// ----------------------------------------------------------------------------

void RenderContext::createComputePipelines(
  VkPipelineLayout pipeline_layout,
  std::vector<gpu::ShaderModule> const& shader_modules,
  Pipeline *pipelines
) const {
  auto descs = ShaderStageDescriptors(
    shader_modules.size(),
    { .entryPoint = kDefaulShaderEntryPoint }
  );
  for (size_t i = 0; i < shader_modules.size(); ++i) {
    descs[i].shader = shader_modules[i];
  }
  createComputePipelines(pipeline_layout, descs, pipelines);
}

// ----------------------------------------------------------------------------

[[nodiscard]]
Pipeline RenderContext::createComputePipeline(
  VkPipelineLayout pipeline_layout,
  gpu::ShaderModule const& shader_module
) const {
  Pipeline pipeline{};
  createComputePipelines(
    pipeline_layout,
    {{ .shader = shader_module, .entryPoint = kDefaulShaderEntryPoint }},
    &pipeline
  );
  return pipeline;
}

// ----------------------------------------------------------------------------

Pipeline RenderContext::createRayTracingPipeline(
  VkPipelineLayout pipeline_layout,
  RayTracingPipelineDescriptor_t const& desc
) const {
  std::vector<VkPipelineShaderStageCreateInfo> stage_infos{};

  // Shaders.
  {
    auto const& s = desc.shaders;

    stage_infos.reserve(
      s.raygens.size() + s.misses.size()        + s.closestHits.size() +
      s.anyHits.size() + s.intersections.size() + s.callables.size()
    );

    auto entry_point{[](auto stage_flag) {
      return kDefaulShaderEntryPoint;

      // switch (stage_flag)
      // {
      //   case VK_SHADER_STAGE_RAYGEN_BIT_KHR:
      //     return "raygenMain";

      //   case VK_SHADER_STAGE_ANY_HIT_BIT_KHR:
      //     return "anyhitMain";

      //   case VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR:
      //     return "closestMain";

      //   case VK_SHADER_STAGE_MISS_BIT_KHR:
      //     return "missMain";

      //   case VK_SHADER_STAGE_INTERSECTION_BIT_KHR:
      //     return "intersectionMain";

      //   case VK_SHADER_STAGE_CALLABLE_BIT_KHR:
      //     return "callableMain";

      //   default:
      //     LOGW("RayTracing entry_point flag not found.");
      //     return kDefaulShaderEntryPoint;
      // }
    }};

    auto insert_shaders{[&](auto const& stages, VkShaderStageFlagBits flag) {
      for (auto const& stage : stages) {
        stage_infos.push_back({
          .sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
          .stage  = flag,
          .module = stage.handle,
          .pName  = entry_point(flag),
        });
      }
    }};

    insert_shaders(s.raygens,        VK_SHADER_STAGE_RAYGEN_BIT_KHR);
    insert_shaders(s.anyHits,        VK_SHADER_STAGE_ANY_HIT_BIT_KHR);
    insert_shaders(s.closestHits,    VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR);
    insert_shaders(s.misses,         VK_SHADER_STAGE_MISS_BIT_KHR);
    insert_shaders(s.intersections,  VK_SHADER_STAGE_INTERSECTION_BIT_KHR);
    insert_shaders(s.callables,      VK_SHADER_STAGE_CALLABLE_BIT_KHR);
  }

  // ShaderGroups.
  std::vector<VkRayTracingShaderGroupCreateInfoKHR> shaderGroups{};
  {
    auto const& sg = desc.shaderGroups;

    shaderGroups.resize(
      sg.raygens.size() + sg.misses.size() + sg.hits.size() + sg.callables.size(),
      {
        .sType = VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR,
        .generalShader      = VK_SHADER_UNUSED_KHR,
        .closestHitShader   = VK_SHADER_UNUSED_KHR,
        .anyHitShader       = VK_SHADER_UNUSED_KHR,
        .intersectionShader = VK_SHADER_UNUSED_KHR
      }
    );
    size_t sg_index{0};
    for (auto const& raygengroup : sg.raygens) {
      LOG_CHECK((raygengroup.type == 0)
             || (raygengroup.type == VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR)
      );
      shaderGroups[sg_index].type = VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR;
      shaderGroups[sg_index].generalShader = raygengroup.generalShader;
      sg_index++;
    }
    for (auto const& missgroup : sg.misses) {
      LOG_CHECK((missgroup.type == 0)
             || (missgroup.type == VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR)
      );
      shaderGroups[sg_index].type = VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR;
      shaderGroups[sg_index].generalShader = missgroup.generalShader;
      sg_index++;
    }
    for (auto const& hitgroup : sg.hits) {
      LOG_CHECK((hitgroup.type == VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR)
             || (hitgroup.type == VK_RAY_TRACING_SHADER_GROUP_TYPE_PROCEDURAL_HIT_GROUP_KHR)
      );
      shaderGroups[sg_index].type               = hitgroup.type;
      shaderGroups[sg_index].closestHitShader   = hitgroup.closestHitShader;
      shaderGroups[sg_index].anyHitShader       = hitgroup.anyHitShader;
      shaderGroups[sg_index].intersectionShader = hitgroup.intersectionShader;
      sg_index++;
    }
    for (auto const& callgroup : sg.callables) {
      LOG_CHECK((callgroup.type == 0)
             || (callgroup.type == VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR)
      );
      shaderGroups[sg_index].type = VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR;
      shaderGroups[sg_index].generalShader = callgroup.generalShader;
      sg_index++;
    }
  }

  VkRayTracingPipelineCreateInfoKHR const raytracing_pipeline_create_info{
    .sType = VK_STRUCTURE_TYPE_RAY_TRACING_PIPELINE_CREATE_INFO_KHR,
    .flags = 0,
    .stageCount = static_cast<uint32_t>(stage_infos.size()),
    .pStages = stage_infos.data(),
    .groupCount = static_cast<uint32_t>(shaderGroups.size()),
    .pGroups = shaderGroups.data(),
    .maxPipelineRayRecursionDepth = desc.maxPipelineRayRecursionDepth,
    .pLibraryInfo = nullptr,
    .pLibraryInterface = nullptr,
    .pDynamicState = nullptr,
    .layout = pipeline_layout,
    .basePipelineHandle = VK_NULL_HANDLE,
    .basePipelineIndex = -1,
  };

  VkDeferredOperationKHR const deferredOperation{ VK_NULL_HANDLE }; // (unused)

  VkPipeline pipeline;
  CHECK_VK(vkCreateRayTracingPipelinesKHR(
    device(),
    deferredOperation,
    pipeline_cache_,
    1,
    &raytracing_pipeline_create_info,
    nullptr,
    &pipeline
  ));

  return Pipeline(
    pipeline_layout,
    pipeline,
    VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR
  );
}

// ----------------------------------------------------------------------------

void RenderContext::destroyPipeline(Pipeline const& pipeline) const {
  vkDestroyPipeline(device(), pipeline.handle(), nullptr);
  if (pipeline.use_internal_layout_) {
    destroyPipelineLayout(pipeline.layout());
  }
}

// ----------------------------------------------------------------------------

VkDescriptorSetLayout RenderContext::createDescriptorSetLayout(
  DescriptorSetLayoutParamsBuffer const& params,
  VkDescriptorSetLayoutCreateFlags const flags
) const {
  return descriptor_set_registry_.createLayout(params, flags);
}

// ----------------------------------------------------------------------------

void RenderContext::destroyDescriptorSetLayout(
  VkDescriptorSetLayout &layout
) const {
  descriptor_set_registry_.destroyLayout(layout);
}

// ----------------------------------------------------------------------------

VkDescriptorSet RenderContext::createDescriptorSet(
  VkDescriptorSetLayout const layout
) const {
  return descriptor_set_registry_.allocateDescriptorSet(layout);
}

// ----------------------------------------------------------------------------

VkDescriptorSet RenderContext::createDescriptorSet(
  VkDescriptorSetLayout const layout,
  std::vector<DescriptorSetWriteEntry> const& entries
) const {
  auto const descriptor_set{ createDescriptorSet(layout) };
  updateDescriptorSet(descriptor_set, entries);
  return descriptor_set;
}

// ----------------------------------------------------------------------------

bool RenderContext::loadImage2D(
  CommandEncoder const& cmd,
  std::string_view filename,
  gpu::Image &image,
  bool is_srgb,
  bool generate_mipmaps
) const {
  bool const is_hdr{ stbi_is_hdr(filename.data()) != 0 };

  assets::ImageData image_data{};

  /* Load an image into host memory. */
  {
    FileReader fr;
    if (!fr.read(filename)) {
      return false;
    }

    stbi_set_flip_vertically_on_load(false);

    bool result{false};
    if (is_hdr) [[unlikely]] {
      result = image_data.loadf(fr.buffer.data(), fr.buffer.size());
    } else {
      result = image_data.load(fr.buffer.data(), fr.buffer.size());
    }

    if (!result || !image_data.pixels()) {
      return false;
    }
  }

  /* Create a device image and upload data to it. */
  {
    uint32_t const layer_count = 1u;
    VkExtent3D const extent{
      .width = static_cast<uint32_t>(image_data.width),
      .height = static_cast<uint32_t>(image_data.height),
      .depth = layer_count,
    };

    VkFormat const format{ is_hdr ? VK_FORMAT_R32G32B32A32_SFLOAT //
                        : is_srgb ? VK_FORMAT_R8G8B8A8_SRGB
                                  : VK_FORMAT_R8G8B8A8_UNORM
    };

    uint32_t levels = 1u;
    if (generate_mipmaps) {
      if (supportsMipmapGeneration(format)) {
        levels = utils::MipLevelCount(extent.width, extent.height);
      } else {
        LOGW("loadImage2D: '{}' format cannot generate mipmaps, skipped.", filename);
      }
    }

    VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT
                            | VK_IMAGE_USAGE_TRANSFER_DST_BIT
                            ;
    if (levels > 1u) {
      usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    }

    image = createImage2D(
      extent.width,
      extent.height,
      layer_count,
      levels,
      format,
      VK_SAMPLE_COUNT_1_BIT,
      usage,
      filename
    );

    /* Copy host data to a staging buffer. */
    auto staging_buffer = createStagingBuffer(
      image_data.bytesize(), image_data.pixels()
    );

    /* Transfer staging device buffer to image memory. */
    {
      VkImageLayout const transfer_layout{ VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL };
      cmd.transitionColorImages(
        { image },
        VK_IMAGE_LAYOUT_UNDEFINED,
        transfer_layout,
        layer_count,
        levels
      );

      cmd.copyBufferToImage(staging_buffer, image, extent, transfer_layout);

      if (levels > 1u) {
        cmd.generateMipmaps(image, { extent.width, extent.height }, levels);
      } else {
        cmd.transitionColorImages(
          { image },
          transfer_layout,
          VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
          layer_count
        );
      }
    }
  }

  return true;
}

// ----------------------------------------------------------------------------

bool RenderContext::loadImage2D(
  std::string_view filename,
  gpu::Image& image,
  bool srgb,
  bool generate_mipmaps
) const {
  auto cmd = createTransientCommandEncoder();
  bool result = loadImage2D(cmd, filename, image, srgb, generate_mipmaps);
  finishTransientCommandEncoder(cmd);
  return result;
}

/* -------------------------------------------------------------------------- */
