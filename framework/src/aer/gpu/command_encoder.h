#ifndef AER_GPU_COMMAND_ENCODER_H_
#define AER_GPU_COMMAND_ENCODER_H_

#include "aer/core/utils.h"
#include "aer/gpu/types.h"
#include "aer/gpu/utils.h"

namespace gpu {
class Allocator;
}

class PostFxInterface;

/* -------------------------------------------------------------------------- */

class RenderPassEncoder;

/**
 * Interface to VkCommandBuffer wrappers.
 *
 * Specify commands shared by all wrappers.
 */
class GenericCommandEncoder {
 public:
  GenericCommandEncoder() = default;

  GenericCommandEncoder(
    VkCommandBuffer command_buffer,
    uint32_t target_queue_index
  ) : handle_(command_buffer)
    , target_queue_index_{target_queue_index}
  {}

  virtual ~GenericCommandEncoder() = default;

  [[nodiscard]]
  VkCommandBuffer handle() const noexcept {
    return handle_;
  }

  [[nodiscard]]
  uint32_t target_queue_index() const noexcept {
    return target_queue_index_;
  }

  // --- Pipeline ---

  void bindPipeline(gpu::PipelineInterface const& pipeline) const {
    currently_bound_pipeline_ = &pipeline;
    vkCmdBindPipeline(handle_, pipeline.bind_point(), pipeline.handle());
  }

  // --- Descriptor Sets ---

  void bindDescriptorSet(
    VkDescriptorSet descriptor_set,
    VkPipelineLayout pipeline_layout,
    VkShaderStageFlags stage_flags,
    uint32_t first_set = 0u,
    std::vector<uint32_t> const* dynamicOffsets = nullptr
  ) const;

  void bindDescriptorSet(
    VkDescriptorSet descriptor_set,
    VkShaderStageFlags stage_flags
  ) const {
    LOG_CHECK( nullptr != currently_bound_pipeline_ );
    bindDescriptorSet(descriptor_set, currently_bound_pipeline_->layout(), stage_flags);
  }

  void pushDescriptorSet(
    gpu::PipelineInterface const& pipeline,
    uint32_t set,
    std::vector<DescriptorSetWriteEntry> const& entries
  ) const;

  // --- Push Constants ---

  template<NonSpanConvertible T>
  void pushConstant(
    T const& value,
    VkPipelineLayout const pipeline_layout,
    VkShaderStageFlags const stage_flags = VK_SHADER_STAGE_ALL_GRAPHICS,
    uint32_t const offset = 0u
  ) const {
    if (vkCmdPushConstants2)
    {
      auto const push_info = VkPushConstantsInfoKHR{
        .sType = VK_STRUCTURE_TYPE_PUSH_CONSTANTS_INFO_KHR,
        .layout = pipeline_layout,
        .stageFlags = stage_flags,
        .offset = offset,
        .size = static_cast<uint32_t>(sizeof(T)),
        .pValues = &value,
      };
      vkCmdPushConstants2(handle_, &push_info);
    }
    else
    {
      vkCmdPushConstants(
        handle_,
        pipeline_layout,
        stage_flags,
        offset,
        static_cast<uint32_t>(sizeof(T)),
        &value
      );
    }
  }

  template<NonSpanConvertible T>
  void pushConstant(
    T const& value,
    VkShaderStageFlags const stage_flags = VK_SHADER_STAGE_ALL_GRAPHICS,
    uint32_t const offset = 0u
  ) const {
    LOG_CHECK(nullptr != currently_bound_pipeline_);
    pushConstant(value, currently_bound_pipeline_->layout(), stage_flags, offset);
  }

  template<SpanConvertible T>
  void pushConstants(
    T const& values,
    VkShaderStageFlags const stage_flags = VK_SHADER_STAGE_ALL_GRAPHICS,
    uint32_t const offset = 0u
  ) const {
    LOG_CHECK(nullptr != currently_bound_pipeline_);
    pushConstants(values, currently_bound_pipeline_->layout(), stage_flags, offset);
  }

  // --- Buffers ---

  inline
  void fillBuffer(gpu::Buffer const& buffer, VkDeviceSize offset, VkDeviceSize bytesize, uint32_t data) const noexcept {
    vkCmdFillBuffer(handle_, buffer.buffer, offset, bytesize, data);
  }

  inline
  void fillBuffer(gpu::Buffer const& buffer, uint32_t data) const noexcept {
    fillBuffer(buffer, 0u, VK_WHOLE_SIZE, data);
  }

  // --- Images ---

  void clearColorImage(gpu::Image const& image, vec4 const& color) const;

  // --- Pipeline Barrier ---

  void pipelineMemoryBarrier(VkMemoryBarrier2 barrier) const;
  void pipelineBufferBarriers(std::vector<VkBufferMemoryBarrier2> barriers) const;
  void pipelineImageBarriers(std::vector<VkImageMemoryBarrier2> barriers) const;

  // --- Query Pool ---

  void resetQueryPool(VkQueryPool queryPool, uint32_t firstQuery, uint32_t queryCount) const noexcept {
    vkCmdResetQueryPool(handle_, queryPool, firstQuery, queryCount);
  }

  void writeTimestamp(VkPipelineStageFlags2 stage, VkQueryPool queryPool, uint32_t query) const {
    vkCmdWriteTimestamp2(handle_, stage, queryPool, query);
  }

  // --- Compute ---

  template<uint32_t groupSizeX = 1u, uint32_t groupSizeY = 1u, uint32_t groupSizeZ = 1u>
  void runKernel(uint32_t gridSizeX = 1u, uint32_t gridSizeY = 1u, uint32_t gridSizeZ = 1u) const {
    dispatch(
      utils::GetKernelGridDim(gridSizeX, groupSizeX),
      utils::GetKernelGridDim(gridSizeY, groupSizeY),
      utils::GetKernelGridDim(gridSizeZ, groupSizeZ)
    );
  }

  void dispatch(uint32_t groupCountX = 1u, uint32_t groupCountY = 1u, uint32_t groupCountZ = 1u) const {
    LOG_CHECK( (groupCountX > 0u) && (groupCountY > 0u) && (groupCountZ > 0u) );
    vkCmdDispatch(handle_,
      groupCountX,
      groupCountY,
      groupCountZ
    );
  }

  void dispatchIndirect(
    gpu::Buffer const& buffer,
    VkDeviceSize offset = 0
  ) const {
    vkCmdDispatchIndirect(handle_, buffer.buffer, offset);
  }

  // --- Ray Tracing ---

  void traceRays(
    gpu::RayTracingAddressRegion const& region,
    uint32_t width,
    uint32_t height,
    uint32_t depth = 1u
  ) const {
    vkCmdTraceRaysKHR(
      handle_,
      &region.raygen,
      &region.miss,
      &region.hit,
      &region.callable,
      width,
      height,
      depth
    );
  }

 protected:
  VkCommandBuffer handle_{};
  uint32_t target_queue_index_{};

 private:
  mutable gpu::PipelineInterface const* currently_bound_pipeline_{};
};

/* -------------------------------------------------------------------------- */

/**
 * Main wrapper used for general operations outside rendering.
 **/
class CommandEncoder : public GenericCommandEncoder {
 public:
  CommandEncoder() = default;
  ~CommandEncoder() = default;

  // --- Buffers ---

  void copyBuffer(
    gpu::Buffer const& src,
    gpu::Buffer const& dst,
    std::vector<VkBufferCopy> const& regions
  ) const noexcept;

  void copyBuffer(
    gpu::Buffer const& src,
    gpu::Buffer const& dst,
    VkBufferCopy const& buffer_copy
  ) const noexcept;

  inline
  void copyBuffer(gpu::Buffer const& src, gpu::Buffer const& dst) const noexcept {
    copyBuffer(src, dst, VkBufferCopy{
      .srcOffset = 0u,
      .dstOffset = 0u,
      .size = VK_WHOLE_SIZE
    });
  }

  // -------------------------------
  // [ WebGPU-like wrapper ]
  size_t copyBufferToBuffer(
    gpu::Buffer const& src,
    size_t src_offset,
    gpu::Buffer const& dst,
    size_t dst_offet,
    size_t size
  ) const;

  size_t copyBufferToBuffer(
    gpu::Buffer const& src,
    gpu::Buffer const& dst,
    size_t size
  ) const {
    return copyBufferToBuffer(src, 0u, dst, 0u, size);
  }
  // -------------------------------

  void transferBufferToDevice(
    void const* host_data,
    size_t const host_data_size,
    gpu::Buffer const& device_buffer,
    size_t const device_buffer_offset = 0u
  ) const;

  [[nodiscard]]
  gpu::Buffer createBufferAndUpload(
    void const* host_data,
    size_t const host_data_size,
    VkBufferUsageFlags2KHR const usage,
    VmaMemoryUsage const memory_usage = VMA_MEMORY_USAGE_AUTO,
    size_t const device_buffer_offset = 0u,
    size_t const device_buffer_size = 0u
  ) const;

  template<SpanConvertible T>
  [[nodiscard]]
  gpu::Buffer createBufferAndUpload(
    T const& host_data,
    VkBufferUsageFlags2KHR const usage = {},
    VmaMemoryUsage const memory_usage = VMA_MEMORY_USAGE_AUTO,
    size_t const device_buffer_offset = 0u,
    size_t const device_buffer_size = 0u
  ) const {
    auto const host_span = std::span(host_data);
    size_t const bytesize{
      sizeof(typename decltype(host_span)::element_type) * host_span.size()
    };
    return createBufferAndUpload(
      host_span.data(), bytesize, usage, memory_usage, device_buffer_offset, device_buffer_size
    );
  }

  // --- Images ---

  void transitionImages(
    std::span<gpu::Image const> images,
    VkImageMemoryBarrier2 const& barrier
  ) const noexcept;

  inline
  void transitionImages(
    std::initializer_list<gpu::Image> images,
    VkImageMemoryBarrier2 const& barrier
  ) const noexcept {
    transitionImages(std::span<gpu::Image const>{images.begin(), images.end()}, barrier);
  }

  void transitionColorImages(
    std::span<gpu::Image const> images,
    VkImageLayout const src_layout,
    VkImageLayout const dst_layout,
    uint32_t layer_count = 1u,
    uint32_t level_count = 1u
  ) const noexcept;

  inline
  void transitionColorImages(
    std::initializer_list<gpu::Image> images,
    VkImageLayout const src_layout,
    VkImageLayout const dst_layout,
    uint32_t layer_count = 1u,
    uint32_t level_count = 1u
  ) const noexcept {
    transitionColorImages(
      std::span<gpu::Image const>{images.begin(), images.end()},
      src_layout,
      dst_layout,
      layer_count,
      level_count
    );
  }

  void copyBufferToImage(
    gpu::Buffer const& src,
    gpu::Image const& dst,
    VkBufferImageCopy const& copy,
    VkImageLayout image_layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL
  ) const {
    vkCmdCopyBufferToImage(
      handle_, src.buffer, dst.image, image_layout, 1u, &copy
    );
  }

  void copyBufferToImage(
    gpu::Buffer const& src,
    gpu::Image const& dst,
    VkExtent3D extent,
    VkImageLayout image_layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL
  ) const {
    VkBufferImageCopy const copy{
      .bufferOffset = 0lu,
      .bufferRowLength = 0u,
      .bufferImageHeight = 0u,
      .imageSubresource = {
        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
        .mipLevel = 0u,
        .baseArrayLayer = 0u,
        .layerCount = 1u,
      },
      .imageOffset = {},
      .imageExtent = extent,
    };
    copyBufferToImage(src, dst, copy, image_layout);
  }

  void blitImage2D(
    gpu::Image const& src,
    VkImageLayout current_src_layout,
    VkImageLayout final_src_layout,
    gpu::Image const& dst,
    VkImageLayout current_dst_layout,
    VkImageLayout final_dst_layout,
    VkExtent2D const& extent,
    uint32_t layer_count,
    VkFilter filter = VK_FILTER_NEAREST
  ) const;

  void generateMipmaps(
    gpu::Image const& image,
    VkExtent2D const& extent,
    uint32_t level_count,
    VkImageLayout final_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
    uint32_t layer_count = 1u
  ) const;

  // --- Rendering ---

  /* Dynamic rendering. */

  [[nodiscard]]
  RenderPassEncoder beginRendering(RenderPassDescriptor const& desc) const;

  [[nodiscard]]
  RenderPassEncoder beginRendering(gpu::RTInterface const& render_target) const;

  [[nodiscard]]
  RenderPassEncoder beginRendering() const;

  void endRendering() const;

  /* Legacy rendering. */

  [[nodiscard]]
  RenderPassEncoder beginRenderPass(gpu::RPInterface const& render_pass) const;

  void endRenderPass() const;

 // protected:
 //  CommandEncoder() = default;

 private:
  CommandEncoder(
    VkCommandBuffer const command_buffer,
    uint32_t const target_queue_index,
    VkDevice const device,
    gpu::Allocator const* allocator_ptr,
    gpu::RTInterface const* default_rt = nullptr,
    VkImageView fragment_density_map_view = VK_NULL_HANDLE
  ) : GenericCommandEncoder(command_buffer, target_queue_index)
    , device_{device}
    , allocator_ptr_{allocator_ptr}
    , default_render_target_ptr_(default_rt)
    , fragment_density_map_view_(fragment_density_map_view)
  {}

  void begin() const {
    VkCommandBufferBeginInfo const cb_begin_info{
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
      .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    CHECK_VK( vkBeginCommandBuffer(handle_, &cb_begin_info) );
  }

  void end() const {
    CHECK_VK( vkEndCommandBuffer(handle_) );
  }

 protected:
  VkDevice device_{};
  gpu::Allocator const* allocator_ptr_{};

  /* Link the default gpu::RTInterface when one is available. */
  gpu::RTInterface const* default_render_target_ptr_{};

  /* Link the bound gpu::RTInterface for auto layout transition. */
  mutable gpu::RTInterface const* current_render_target_ptr_{};

  VkImageView fragment_density_map_view_{VK_NULL_HANDLE}; //

 public:
  friend class Context;
  friend class Renderer;
};

/* -------------------------------------------------------------------------- */

/**
 * Specialized wrapper for rendering operations.
 **/
class RenderPassEncoder : public GenericCommandEncoder {
 public:
  static constexpr bool kDefaultViewportFlipY{ true };

 public:
  ~RenderPassEncoder() = default;

  // --- Dynamic States ---

  void setViewport(
    float x,
    float y,
    float width,
    float height,
    bool flip_y = kDefaultViewportFlipY
  ) const;

  void setScissor(
    int32_t x,
    int32_t y,
    uint32_t width,
    uint32_t height
  ) const;

  void setViewportScissor(
    VkRect2D const rect,
    bool flip_y = kDefaultViewportFlipY
  ) const;

  void setViewportScissor(
    VkExtent2D const extent,
    bool flip_y = kDefaultViewportFlipY
  ) const {
    setViewportScissor({{0, 0}, extent}, flip_y);
  }

  void setPrimitiveTopology(VkPrimitiveTopology const topology) const {
    vkCmdSetPrimitiveTopology(handle_, topology);
  }

  void setCullMode(VkCullModeFlags cull_mode) const {
    vkCmdSetCullMode(handle_, cull_mode);
  }

  void setVertexInput(VertexInputDescriptor const& vertex_input_descriptor) const {
    LOG_CHECK(vkCmdSetVertexInputEXT);
    vkCmdSetVertexInputEXT(
      handle_,
      static_cast<uint32_t>(vertex_input_descriptor.bindings.size()),
      vertex_input_descriptor.bindings.data(),
      static_cast<uint32_t>(vertex_input_descriptor.attributes.size()),
      vertex_input_descriptor.attributes.data()
    );
  }

  // --- Buffer binding ---

  void bindVertexBuffer(
    gpu::Buffer const& buffer,
    uint32_t binding = 0u,
    uint64_t offset = 0u
  ) const {
    vkCmdBindVertexBuffers(
      handle_, binding, 1u, &buffer.buffer, &offset
    );
  }

  void bindVertexBuffer(
    gpu::Buffer const& buffer,
    uint32_t binding,
    uint64_t offset,
    uint64_t stride
  ) const {
    // VK_EXT_extended_dynamic_state or VK_VERSION_1_3
    vkCmdBindVertexBuffers2(
      handle_, binding, 1u, &buffer.buffer, &offset, nullptr, &stride
    );
  }

  void bindIndexBuffer(
    gpu::Buffer const& buffer,
    VkIndexType const index_type = VK_INDEX_TYPE_UINT32,
    VkDeviceSize const offset = 0u,
    VkDeviceSize const size = VK_WHOLE_SIZE
  ) const {
    if (vkCmdBindIndexBuffer2KHR) {
      // VK_KHR_maintenance5 or VK_VERSION_1_4
      vkCmdBindIndexBuffer2KHR(
        handle_, buffer.buffer, offset, size, index_type
      );
    } else {
      vkCmdBindIndexBuffer(
        handle_, buffer.buffer, offset, index_type
      );
    }
  }

  // --- Draw ---

  void draw(
    uint32_t vertex_count,
    uint32_t instance_count = 1u,
    uint32_t first_vertex = 0u,
    uint32_t first_instance = 0u
  ) const noexcept {
    vkCmdDraw(handle_, vertex_count, instance_count, first_vertex, first_instance);
  }

  void drawIndirect(
    gpu::Buffer const& buffer,
    VkDeviceSize offset = 0u,
    uint32_t drawCount = 1u,
    uint32_t stride = 0u
  ) const noexcept {
    vkCmdDrawIndirect(handle_, buffer.buffer, offset, drawCount, stride);
  }

  void drawIndexed(
    uint32_t index_count,
    uint32_t instance_count = 1u,
    uint32_t first_index = 0u,
    int32_t vertex_offset = 0,
    uint32_t first_instance = 0u
  ) const noexcept {
    vkCmdDrawIndexed(
      handle_,
      index_count,
      instance_count,
      first_index,
      vertex_offset,
      first_instance
    );
  }

  void drawIndexedIndirect(
    gpu::Buffer const& buffer,
    VkDeviceSize offset = 0u,
    uint32_t drawCount = 1u,
    uint32_t stride = sizeof(VkDrawIndexedIndirectCommand)
  ) const noexcept {
    vkCmdDrawIndexedIndirect(handle_, buffer.buffer, offset, drawCount, stride);
  }

  void bindAndDraw(
    DrawDescriptor const& desc,
    gpu::Buffer const& vertex_buffer,
    gpu::Buffer const& index_buffer
  ) const;

  void bindAndDraw(
    DrawDescriptor const& desc,
    gpu::Buffer const& vertex_buffer,
    gpu::Buffer const& index_buffer,
    uint64_t vertex_base,
    uint32_t instance_count
  ) const;

 private:
  RenderPassEncoder(
    VkCommandBuffer const command_buffer,
    uint32_t target_queue_index
  ) : GenericCommandEncoder(command_buffer, target_queue_index)
  {}

 public:
  friend class CommandEncoder;
};

/* -------------------------------------------------------------------------- */

#endif // AER_GPU_COMMAND_ENCODER_H_
