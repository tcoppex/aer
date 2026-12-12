#include "aer/gpu/command_encoder.h"
#include "aer/gpu/allocator.h"

/* -------------------------------------------------------------------------- */

void GenericCommandEncoder::bindDescriptorSet(
  VkDescriptorSet descriptor_set,
  VkPipelineLayout pipeline_layout,
  VkShaderStageFlags stage_flags,
  uint32_t first_set,
  std::vector<uint32_t> const* dynamicOffsets
) const {
  bool const hasDynamicOffset = dynamicOffsets && !dynamicOffsets->empty();
  uint32_t const dynamicOffsetCount = static_cast<uint32_t>(hasDynamicOffset
    ? dynamicOffsets->size()
    : 0u
  );
  uint32_t const* pDynamicOffsets = hasDynamicOffset
    ? dynamicOffsets->data()
    : nullptr
    ;

  if (vkCmdBindDescriptorSets2)
  {
    // (requires VK_KHR_maintenance6 or VK_VERSION_1_4)
    auto const bind_desc_sets_info = VkBindDescriptorSetsInfoKHR{
      .sType = VK_STRUCTURE_TYPE_BIND_DESCRIPTOR_SETS_INFO_KHR,
      .stageFlags = stage_flags,
      .layout = pipeline_layout,
      .firstSet = first_set,
      .descriptorSetCount = 1u,
      .pDescriptorSets = &descriptor_set,
      .dynamicOffsetCount = dynamicOffsetCount,
      .pDynamicOffsets = pDynamicOffsets,
    };
    vkCmdBindDescriptorSets2(handle_, &bind_desc_sets_info);
  }
  else
  {
    // LOG_CHECK(nullptr != currently_bound_pipeline_);

    // we  derive bindpoint from stage_flags..
    VkPipelineBindPoint bind_point{};
    if (stage_flags < VK_SHADER_STAGE_COMPUTE_BIT) {
      bind_point = (VkPipelineBindPoint)(
        bind_point | VK_PIPELINE_BIND_POINT_GRAPHICS
      );
    }
    if (stage_flags == VK_SHADER_STAGE_COMPUTE_BIT) {
      bind_point = (VkPipelineBindPoint)(
        bind_point | VK_PIPELINE_BIND_POINT_COMPUTE
      );
    }
    if (stage_flags > VK_SHADER_STAGE_COMPUTE_BIT) {
      bind_point = (VkPipelineBindPoint)(
        bind_point | VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR
      );
    }

    vkCmdBindDescriptorSets(
      handle_,
      bind_point,
      pipeline_layout,
      first_set,
      1u,
      &descriptor_set,
      dynamicOffsetCount,
      pDynamicOffsets
    );
  }
}

// ----------------------------------------------------------------------------

void GenericCommandEncoder::pushDescriptorSet(
  gpu::PipelineInterface const& pipeline,
  uint32_t set,
  std::vector<DescriptorSetWriteEntry> const& entries
) const {
  DescriptorSetWriteEntry::Result out{};
  vk_utils::TransformDescriptorSetWriteEntries(
    VK_NULL_HANDLE,
    entries,
    out
  );

  // (requires VK_KHR_get_physical_device_properties2 or VK_VERSION_1_4)
  LOG_CHECK(vkCmdPushDescriptorSetKHR != nullptr);
  vkCmdPushDescriptorSet(
    handle_,
    pipeline.bind_point(),
    pipeline.layout(),
    set,
    static_cast<uint32_t>(out.write_descriptor_sets.size()),
    out.write_descriptor_sets.data()
  );
}

// ----------------------------------------------------------------------------

void GenericCommandEncoder::clearColorImage(
  gpu::Image const& image,
  vec4 const& color
  ) const {
  auto subresourceRange = VkImageSubresourceRange{
    .aspectMask     = VK_IMAGE_ASPECT_COLOR_BIT,
    .baseMipLevel   = 0,
    .levelCount     = 1,
    .baseArrayLayer = 0,
    .layerCount     = 1,
  };
  vkCmdClearColorImage(
    handle_,
    image.image,
    VK_IMAGE_LAYOUT_GENERAL, // VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL
    reinterpret_cast<const VkClearColorValue*>(&color),
    1u,
    &subresourceRange
  );
}

// ----------------------------------------------------------------------------

void GenericCommandEncoder::pipelineMemoryBarrier(VkMemoryBarrier2 barrier) const {
  barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
  auto const dependency = VkDependencyInfo{
    .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
    .memoryBarrierCount = 1u,
    .pMemoryBarriers = &barrier,
  };
  vkCmdPipelineBarrier2(handle_, &dependency);
}

// ----------------------------------------------------------------------------

void GenericCommandEncoder::pipelineBufferBarriers(
  std::vector<VkBufferMemoryBarrier2> barriers
) const {
  for (auto& bb : barriers) {
    bb.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2;
    bb.srcQueueFamilyIndex = (bb.srcQueueFamilyIndex == 0u) ? VK_QUEUE_FAMILY_IGNORED
                                                            : bb.srcQueueFamilyIndex;
    bb.dstQueueFamilyIndex = (bb.dstQueueFamilyIndex == 0u) ? VK_QUEUE_FAMILY_IGNORED
                                                            : bb.dstQueueFamilyIndex;
    bb.size = (bb.size == 0ULL) ? VK_WHOLE_SIZE : bb.size;
  }

  auto const dependency = VkDependencyInfo{
    .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
    .bufferMemoryBarrierCount = static_cast<uint32_t>(barriers.size()),
    .pBufferMemoryBarriers = barriers.data(),
  };

  // (requires VK_KHR_synchronization2 or VK_VERSION_1_3)
  vkCmdPipelineBarrier2(handle_, &dependency);
}

// ----------------------------------------------------------------------------

void GenericCommandEncoder::pipelineImageBarriers(
  std::vector<VkImageMemoryBarrier2> barriers
) const {
  // NOTE: we only have to set the old & new layout, as the mask will be automatically derived for generic cases
  //       when none are provided.

  for (auto& bb : barriers) {
    auto const [src_stage, src_access] = vk_utils::MakePipelineStageAccessTuple(bb.oldLayout);
    auto const [dst_stage, dst_access] = vk_utils::MakePipelineStageAccessTuple(bb.newLayout);
    bb.sType               = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    bb.srcStageMask        = (bb.srcStageMask == 0u) ? src_stage : bb.srcStageMask;
    bb.srcAccessMask       = (bb.srcAccessMask == 0u) ? src_access : bb.srcAccessMask;
    bb.dstStageMask        = (bb.dstStageMask == 0u) ? dst_stage : bb.dstStageMask;
    bb.dstAccessMask       = (bb.dstAccessMask == 0u) ? dst_access : bb.dstAccessMask;
    bb.srcQueueFamilyIndex = (bb.srcQueueFamilyIndex == 0u) ? VK_QUEUE_FAMILY_IGNORED : bb.srcQueueFamilyIndex; //
    bb.dstQueueFamilyIndex = (bb.dstQueueFamilyIndex == 0u) ? VK_QUEUE_FAMILY_IGNORED : bb.dstQueueFamilyIndex; //
    bb.subresourceRange    = (bb.subresourceRange.aspectMask == 0u) ? VkImageSubresourceRange{VK_IMAGE_ASPECT_COLOR_BIT, 0u, 1u, 0u, 1u}
                                                                    : bb.subresourceRange
                                                                    ;
  }
  VkDependencyInfo const dependency{
    .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
    .imageMemoryBarrierCount = static_cast<uint32_t>(barriers.size()),
    .pImageMemoryBarriers = barriers.data(),
  };
  vkCmdPipelineBarrier2(handle_, &dependency);
}

/* -------------------------------------------------------------------------- */

void CommandEncoder::copyBuffer(
  gpu::Buffer const& src,
  gpu::Buffer const& dst,
  VkBufferCopy const& buffer_copy
) const noexcept {
  vkCmdCopyBuffer(handle_, src.buffer, dst.buffer, 1u, &buffer_copy);
}

// ----------------------------------------------------------------------------

void CommandEncoder::copyBuffer(
  gpu::Buffer const& src,
  gpu::Buffer const& dst,
  std::vector<VkBufferCopy> const& regions
) const noexcept {
  vkCmdCopyBuffer(
    handle_, src.buffer, dst.buffer, static_cast<uint32_t>(regions.size()), regions.data()
  );
}

// ----------------------------------------------------------------------------

size_t CommandEncoder::copyBufferToBuffer(
  gpu::Buffer const& src,
  size_t src_offset,
  gpu::Buffer const& dst,
  size_t dst_offet,
  size_t size
) const {
  LOG_CHECK(size > 0);
  copyBuffer(src, dst, {
    .srcOffset = src_offset,
    .dstOffset = dst_offet,
    .size = size,
  });
  return src_offset + size;
}

// ----------------------------------------------------------------------------

void CommandEncoder::transitionImages(
  std::span<gpu::Image const> images,
  VkImageMemoryBarrier2 const& barrier
) const noexcept {
  std::vector<VkImageMemoryBarrier2> barriers(images.size(), barrier);
  for (size_t i = 0u; i < images.size(); ++i) {
    barriers[i].image = images[i].image;
  }
  pipelineImageBarriers(barriers);
}

// ----------------------------------------------------------------------------

void CommandEncoder::transitionColorImages(
  std::span<gpu::Image const> images,
  VkImageLayout const src_layout,
  VkImageLayout const dst_layout,
  uint32_t layer_count,
  uint32_t level_count
) const noexcept {
  /// [devnote] This is an helper method to transition multiple 2d images sharing
  //      the same layer / level counts, using the default VkImageMemoryBarrier2
  //      params as defined in 'GenericCommandEncoder::pipelineImageBarriers'.
  transitionImages(images, VkImageMemoryBarrier2{
    .oldLayout = src_layout,
    .newLayout = dst_layout,
    .subresourceRange = {
      .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
      .baseMipLevel = 0u,
      .levelCount = level_count,
      .baseArrayLayer = 0u,
      .layerCount = layer_count
    },
  });
}

// ----------------------------------------------------------------------------

void CommandEncoder::blitImage2D(
  gpu::Image const& src,
  VkImageLayout current_src_layout,
  VkImageLayout final_src_layout,
  gpu::Image const& dst,
  VkImageLayout current_dst_layout,
  VkImageLayout final_dst_layout,
  VkExtent2D const& extent,
  uint32_t layer_count,
  VkFilter const filter
) const {
  auto const subresourceLayers = VkImageSubresourceLayers{
    .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
    .mipLevel = 0,
    .baseArrayLayer = 0,
    .layerCount = layer_count,
  };
  auto const blitSize = VkOffset3D{
    static_cast<int32_t>(extent.width),
    static_cast<int32_t>(extent.height),
    1
  };
  auto const blitRegion = VkImageBlit{
    .srcSubresource = subresourceLayers,
    .srcOffsets = {{0, 0, 0}, blitSize},
    .dstSubresource = subresourceLayers,
    .dstOffsets = {{0, 0, 0}, blitSize},
  };

  auto const subresourceRange = VkImageSubresourceRange{
    VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, layer_count
  };

  // 1. Transition to Transfer Layouts
  pipelineImageBarriers({
    {
      .oldLayout = current_src_layout,
      .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
      .image = src.image,
      .subresourceRange = subresourceRange,
    },
    {
      .oldLayout = current_dst_layout,
      .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
      .image = dst.image,
      .subresourceRange = subresourceRange,
    },
  });

  // 2. Perform the Blit
  vkCmdBlitImage(
    handle_,
    src.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
    dst.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
    1, &blitRegion,
    filter
  );

  // 3. Transition to Final Layouts (Prepare for Present/Shader Read)
  pipelineImageBarriers({
    {
      .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
      .newLayout = final_src_layout,
      .image = src.image,
      .subresourceRange = subresourceRange,
    },
    {
      .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
      .newLayout = final_dst_layout,
      .image = dst.image,
      .subresourceRange = subresourceRange,
    },
  });
}

// ----------------------------------------------------------------------------

void CommandEncoder::generateMipmaps(
  gpu::Image const& image,
  VkExtent2D const& extent,
  uint32_t const level_count,
  VkImageLayout const final_layout,
  uint32_t const layer_count
) const {
  LOG_CHECK(level_count > 0u);

  /* Build levels [1, level_count) of an image from its level 0 via linear blits.
   * Requires every level to be in TRANSFER_DST_OPTIMAL with level 0 filled; all
   * levels end in `final_layout`.
   *
   * [TODO?] Alternatively, use custom compute pipelines.
   */


  auto const make_range = [layer_count](uint32_t base, uint32_t count) {
    return VkImageSubresourceRange{
      VK_IMAGE_ASPECT_COLOR_BIT, base, count, 0u, layer_count
    };
  };

  auto const make_barrier = [&](
    VkImageLayout old_layout,
    VkImageLayout new_layout,
    VkImageSubresourceRange const& range
  ) {
    return VkImageMemoryBarrier2{
      .oldLayout = old_layout,
      .newLayout = new_layout,
      .image = image.image,
      .subresourceRange = range,
    };
  };

  auto const level_end = [&](uint32_t level) {
    return VkOffset3D{
      static_cast<int32_t>(std::max(extent.width  >> level, 1u)),
      static_cast<int32_t>(std::max(extent.height >> level, 1u)),
      1
    };
  };

  for (uint32_t level = 1u; level < level_count; ++level) {
    pipelineImageBarriers({ make_barrier(
      VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
      VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
      make_range(level - 1u, 1u)
    )});

    VkImageBlit const region{
      .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level - 1u, 0u, layer_count},
      .srcOffsets = {{0, 0, 0}, level_end(level - 1u)},
      .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0u, layer_count},
      .dstOffsets = {{0, 0, 0}, level_end(level)},
    };
    vkCmdBlitImage(
      handle_,
      image.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
      image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
      1u, &region,
      VK_FILTER_LINEAR
    );
  }

  // Levels [0, N-2] are TRANSFER_SRC, the last one is still TRANSFER_DST.
  std::vector<VkImageMemoryBarrier2> barriers{};
  if (level_count > 1u) {
    barriers.push_back(make_barrier(
      VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, final_layout, make_range(0u, level_count - 1u)
    ));
  }
  barriers.push_back(make_barrier(
    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, final_layout, make_range(level_count - 1u, 1u)
  ));
  pipelineImageBarriers(std::move(barriers));
}

// ----------------------------------------------------------------------------

void CommandEncoder::transferBufferToDevice(
  void const* host_data,
  size_t const host_data_size,
  gpu::Buffer const& device_buffer,
  size_t const device_buffer_offset
) const {
  LOG_CHECK(host_data != nullptr);
  LOG_CHECK(host_data_size > 0u);

  if (host_data_size < 65536u) {
    vkCmdUpdateBuffer(
      handle_,
      device_buffer.buffer,
      device_buffer_offset,
      host_data_size,
      host_data
    );
  } else {
    // [TODO] Staging buffers need better cleaning / garbage collection !
    auto staging_buffer = allocator_ptr_->createStagingBuffer(host_data_size, host_data);
    copyBuffer(staging_buffer, device_buffer, {
      .dstOffset  = device_buffer_offset,
      .size       = host_data_size
    });
    pipelineBufferBarriers({
      {
        .srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
        .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
        .dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT
                      | VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT
                      ,
        .dstAccessMask = VK_ACCESS_2_SHADER_READ_BIT
                       | VK_ACCESS_2_SHADER_WRITE_BIT,
        .buffer = device_buffer.buffer,
      },
    });
  }
}

// ----------------------------------------------------------------------------

gpu::Buffer CommandEncoder::createBufferAndUpload(
  void const* host_data,
  size_t const host_data_size,
  VkBufferUsageFlags2KHR const usage,
  VmaMemoryUsage const memory_usage,
  size_t const device_buffer_offset,
  size_t const device_buffer_size
) const {
  LOG_CHECK(host_data != nullptr);
  LOG_CHECK(host_data_size > 0u);

  size_t const buffer_bytesize = (device_buffer_size > 0)
                                ? device_buffer_size
                                : host_data_size
                                ;
  LOG_CHECK(host_data_size <= buffer_bytesize);

  auto device_buffer{allocator_ptr_->createBuffer(
    static_cast<VkDeviceSize>(buffer_bytesize),
    usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
    memory_usage
  )};
  transferBufferToDevice(
    host_data, host_data_size, device_buffer, device_buffer_offset
  );

  return device_buffer;
}

// ----------------------------------------------------------------------------

RenderPassEncoder CommandEncoder::beginRendering(RenderPassDescriptor const& desc) const {
  auto rendering_info = VkRenderingInfoKHR{
    .sType                = VK_STRUCTURE_TYPE_RENDERING_INFO_KHR,
    .pNext                = nullptr,
    .flags                = 0b0u,
    .renderArea           = desc.renderArea,
    .layerCount           = 1u,
    .viewMask             = desc.viewMask,
    .colorAttachmentCount = static_cast<uint32_t>(desc.colorAttachments.size()),
    .pColorAttachments    = desc.colorAttachments.data(),
    .pDepthAttachment     = &desc.depthAttachment,
    .pStencilAttachment   = &desc.stencilAttachment, //
  };

  auto fdm_info = VkRenderingFragmentDensityMapAttachmentInfoEXT{
  .sType       = VK_STRUCTURE_TYPE_RENDERING_FRAGMENT_DENSITY_MAP_ATTACHMENT_INFO_EXT,
  .imageView   = desc.fragmentDensityMapView,
  .imageLayout = VK_IMAGE_LAYOUT_FRAGMENT_DENSITY_MAP_OPTIMAL_EXT,
  };
  if (desc.fragmentDensityMapView != VK_NULL_HANDLE) {
    rendering_info.pNext = &fdm_info;
  }

  vkCmdBeginRendering(handle_, &rendering_info);

  return RenderPassEncoder(handle_, target_queue_index());
}

// ----------------------------------------------------------------------------

RenderPassEncoder CommandEncoder::beginRendering(
  gpu::RTInterface const& render_target
) const {
  auto const& colors = render_target.color_attachments();
  auto depthStencilImageView = render_target.depth_stencil_attachment().view;

  /* Dynamic rendering required color images to be in the COLOR_ATTACHMENT layout. */
  transitionColorImages(
    colors,
    VK_IMAGE_LAYOUT_UNDEFINED,
    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
    render_target.layer_count()
  );

  auto desc = RenderPassDescriptor{
    .colorAttachments = {},
    .depthAttachment = {
      .sType       = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO_KHR,
      .imageView   = depthStencilImageView,
      .imageLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL_KHR,
      .loadOp      = VK_ATTACHMENT_LOAD_OP_CLEAR,
      .storeOp     = VK_ATTACHMENT_STORE_OP_STORE,
      .clearValue  = render_target.depth_stencil_clear_value(),
    },
    .stencilAttachment = {
      .sType       = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO_KHR,
      .imageView   = depthStencilImageView,
      .imageLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL_KHR,
      .loadOp      = VK_ATTACHMENT_LOAD_OP_CLEAR,
      .storeOp     = VK_ATTACHMENT_STORE_OP_STORE,
      .clearValue  = render_target.depth_stencil_clear_value(),
    },
    .renderArea = {
      .offset = {0, 0},
      .extent = render_target.surface_size()
    },
    .viewMask = render_target.view_mask(),
  };

  // Setup the COLOR attachment depending on MSAA usage.
  desc.colorAttachments.resize(colors.size(), VkRenderingAttachmentInfo{
    .sType              = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO_KHR,
    .imageLayout        = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL_KHR,
    .resolveMode        = VK_RESOLVE_MODE_NONE,
    .resolveImageView   = VK_NULL_HANDLE,
    .resolveImageLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    .storeOp            = VK_ATTACHMENT_STORE_OP_STORE,
  });
  if (render_target.use_msaa())
  {
    for (size_t i = 0u; i < colors.size(); ++i) {
      auto& attach = desc.colorAttachments[i];
      attach.imageView  = colors[i].view;
      attach.loadOp     = render_target.color_load_op(i);
      attach.clearValue = render_target.color_clear_value(i);

      if constexpr (kDebugManualMsaaResolve) {
        attach.storeOp            = VK_ATTACHMENT_STORE_OP_STORE;
        attach.resolveMode        = VK_RESOLVE_MODE_NONE;
        attach.resolveImageView   = VK_NULL_HANDLE;
        attach.resolveImageLayout = VK_IMAGE_LAYOUT_UNDEFINED;
      } else {
        attach.storeOp            = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attach.resolveMode        = VK_RESOLVE_MODE_AVERAGE_BIT;
        attach.resolveImageView   = render_target.resolve_attachment(i).view;
        attach.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
      }
    }
    // depth & stencil attachment is transient under MSAA
    desc.depthAttachment.storeOp    = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    desc.stencilAttachment.storeOp  = VK_ATTACHMENT_STORE_OP_DONT_CARE;
  }
  else
  {
    for (size_t i = 0u; i < colors.size(); ++i) {
      auto& attach = desc.colorAttachments[i];
      attach.imageView  = colors[i].view;
      attach.loadOp     = render_target.color_load_op(i);
      attach.clearValue = render_target.color_clear_value(i);
    }
  }

  // -----------------------------
  // Foveated Rendering.
  if (&render_target == default_render_target_ptr_) {
    desc.fragmentDensityMapView = fragment_density_map_view_; //
  }
  // -----------------------------

  current_render_target_ptr_ = &render_target;

  return beginRendering(desc);
}

// ----------------------------------------------------------------------------

RenderPassEncoder CommandEncoder::beginRendering() const {
  LOG_CHECK( default_render_target_ptr_ != nullptr );
  auto pass = beginRendering( *default_render_target_ptr_ );
  pass.setViewportScissor(default_render_target_ptr_->surface_size()); //
  return pass;
}

// ----------------------------------------------------------------------------

void CommandEncoder::endRendering() const {
  vkCmdEndRendering(handle_);

  if (current_render_target_ptr_ != nullptr) [[likely]]
  {
    auto const& rt = *current_render_target_ptr_;
    uint32_t const layers = rt.layer_count();

    if (kDebugManualMsaaResolve && rt.use_msaa())
    {
      auto const& colors   = rt.color_attachments();
      auto const& resolves = rt.resolve_attachments();

      transitionColorImages(colors,   VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, layers);
      transitionColorImages(resolves, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, layers);

      VkExtent2D const size = rt.surface_size();
      VkImageResolve const region{
        .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, layers},
        .srcOffset      = {0, 0, 0},
        .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, layers},
        .dstOffset      = {0, 0, 0},
        .extent         = {size.width, size.height, 1},
      };

      for (size_t i = 0; i < colors.size(); ++i) {
        vkCmdResolveImage(
          handle_,
          colors[i].image,
          VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
          resolves[i].image,
          VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
          1, &region
        );
      }

      transitionColorImages(resolves, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, layers);
    }
    else
    {
      auto const& images = rt.use_msaa() ? rt.resolve_attachments()
                                         : rt.color_attachments();
      transitionColorImages(
        images,
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        layers
      );
    }

    current_render_target_ptr_ = nullptr;
  }
}

// ----------------------------------------------------------------------------

RenderPassEncoder CommandEncoder::beginRenderPass(gpu::RPInterface const& render_pass) const {
  auto const& clear_values = render_pass.clear_values();

  VkRenderPassBeginInfo const render_pass_begin_info{
    .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
    .renderPass = render_pass.render_pass(),
    .framebuffer = render_pass.swap_attachment(),
    .renderArea = {
      .extent = render_pass.surface_size(),
    },
    .clearValueCount = static_cast<uint32_t>(clear_values.size()),
    .pClearValues = clear_values.data(),
  };
  vkCmdBeginRenderPass(handle_, &render_pass_begin_info, VK_SUBPASS_CONTENTS_INLINE);

  return RenderPassEncoder(handle_, target_queue_index());
}

// ----------------------------------------------------------------------------

void CommandEncoder::endRenderPass() const {
  vkCmdEndRenderPass(handle_);
}

/* -------------------------------------------------------------------------- */

void RenderPassEncoder::setViewport(float x, float y, float width, float height, bool flip_y) const {
  VkViewport const vp{
    .x = x,
    .y = y + (flip_y ? height : 0.0f),
    .width = width,
    .height = height * (flip_y ? -1.0f : 1.0f),
    .minDepth = 0.0f,
    .maxDepth = 1.0f,
  };
  vkCmdSetViewport(handle_, 0u, 1u, &vp);
}

// ----------------------------------------------------------------------------

void RenderPassEncoder::setScissor(int32_t x, int32_t y, uint32_t width, uint32_t height) const {
  VkRect2D const rect{
    .offset = {
      .x = x,
      .y = y,
    },
    .extent = {
      .width = width,
      .height = height,
    },
  };
  vkCmdSetScissor(handle_, 0u, 1u, &rect);
}

// ----------------------------------------------------------------------------

void RenderPassEncoder::setViewportScissor(VkRect2D const rect, bool flip_y) const {
  float const x = static_cast<float>(rect.offset.x);
  float const y = static_cast<float>(rect.offset.y);
  float const w = static_cast<float>(rect.extent.width);
  float const h = static_cast<float>(rect.extent.height);
  setViewport(x, y, w, h, flip_y);
  setScissor(rect.offset.x, rect.offset.y, rect.extent.width, rect.extent.height);
}

// ----------------------------------------------------------------------------

void RenderPassEncoder::bindAndDraw(
  DrawDescriptor const& desc,
  gpu::Buffer const& vertex_buffer,
  gpu::Buffer const& index_buffer
) const {
  bindAndDraw(desc, vertex_buffer, index_buffer, desc.vertexOffset, desc.instanceCount);
}

// ----------------------------------------------------------------------------

void RenderPassEncoder::bindAndDraw(
  DrawDescriptor const& desc,
  gpu::Buffer const& vertex_buffer,
  gpu::Buffer const& index_buffer,
  uint64_t vertex_base,
  uint32_t instance_count
) const {
  // Vertex Input.
  {
    auto const& vi{desc.vertexInput};

    // (shoud be disabled when vertex input is not dynamic)
    setVertexInput(vi);

    for (size_t i = 0; i < vi.bindings.size(); ++i) {
      bindVertexBuffer(
        vertex_buffer,
        vi.bindings[i].binding,
        vertex_base + (vi.vertexBufferOffsets[i] - desc.vertexOffset)
      );
    }
  }

  // Topology.
  // setPrimitiveTopology(desc.topology);

  // Draw.
  if (desc.indexCount > 0u) [[likely]] {
    bindIndexBuffer(index_buffer, desc.indexType, desc.indexOffset);
    drawIndexed(desc.indexCount, instance_count);
  } else {
    draw(desc.vertexCount, instance_count);
  }
}

/* -------------------------------------------------------------------------- */
