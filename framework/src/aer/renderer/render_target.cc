#include "aer/renderer/render_target.h"

#include "aer/gpu/context.h"

/* -------------------------------------------------------------------------- */

RenderTarget::RenderTarget(Context const& context)
  : context_ptr_(&context)
{}

// ----------------------------------------------------------------------------

void RenderTarget::setup(Descriptor const& desc) {
  desc_ = desc;
  surface_size_ = {};
  colors_.resize(desc.colors.size());
  resolves_.resize(desc.colors.size());
  resize(desc.size.width, desc.size.height);
}

// ----------------------------------------------------------------------------

void RenderTarget::release() {
  LOG_CHECK(context_ptr_ != nullptr);

  context_ptr_->destroyImage(depth_stencil_);
  for(auto& resolve : resolves_) {
    if (resolve.valid()) {
      context_ptr_->destroyImage(resolve);
    }
  }
  for(auto& color : colors_) {
    context_ptr_->destroyImage(color);
  }
}

// ----------------------------------------------------------------------------

bool RenderTarget::resize(uint32_t w, uint32_t h) {
  if ((w == surface_size_.width)
   && (h == surface_size_.height)) {
    return false;
  }
  release();

  surface_size_ = {
    .width = w,
    .height = h,
  };
  uint32_t const levels = 1u; //

  VkImageCreateFlags create_flags{};

  // [VK_EXT_fragment_density_map] when enabled and
  // 'fragmentDensityMapNonSubsampledImages' is not set, each color/depth/stencil
  // attachments within a foveated render pass need this flag.
  if (use_msaa() && desc_.foveated) {
    create_flags |= VK_IMAGE_CREATE_SUBSAMPLED_BIT_EXT;
  }

  /* Create color images. */
  auto colorUsages = use_msaa()
    ? (kDebugManualMsaaResolve
         ? VkImageUsageFlags(VK_IMAGE_USAGE_TRANSFER_SRC_BIT)
         : VkImageUsageFlags(VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT))
    : kDefaultColorImageUsageFlags;
  colorUsages |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;

  for (size_t i = 0; i < colors_.size(); ++i) {

    bool const is_srgb = desc_.colors[i].format == VK_FORMAT_R8G8B8A8_SRGB
                      || desc_.colors[i].format == VK_FORMAT_B8G8R8A8_SRGB;
    auto const usages = is_srgb
      ? (colorUsages & ~VkImageUsageFlags(VK_IMAGE_USAGE_STORAGE_BIT))
      : colorUsages;

    colors_[i] = context_ptr_->createImage2D(
      surface_size_.width,
      surface_size_.height,
      desc_.array_size,
      levels,
      desc_.colors[i].format,
      desc_.sample_count,
      usages,
      desc_.debug_prefix + "::Color" + std::to_string(i),
      create_flags
    );
  }

  /* When using MSAA we need to allocate additional resolve buffers. */
  if (use_msaa()) {
    LOG_CHECK(resolves_.size() == colors_.size());

    auto resolveColorUsages = VkImageUsageFlags{
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT
      | kDefaultColorImageUsageFlags
      | (kDebugManualMsaaResolve ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0)
    };

    for (size_t i = 0; i < resolves_.size(); ++i) {
      resolves_[i] = context_ptr_->createImage2D(
        surface_size_.width,
        surface_size_.height,
        desc_.array_size,
        levels,
        desc_.colors[i].format,
        VK_SAMPLE_COUNT_1_BIT,
        resolveColorUsages,
        desc_.debug_prefix + "::ResolveColor" + std::to_string(i)
      );
    }
  }

  /* Create an optional depth-stencil buffer. */
  if (desc_.depth_stencil.format != VK_FORMAT_UNDEFINED) {
    auto depthStencilUsage = use_msaa() ? VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT
                                        : VK_IMAGE_USAGE_SAMPLED_BIT
                                        ;
    depth_stencil_ = context_ptr_->createImage2D(
      surface_size_.width,
      surface_size_.height,
      desc_.array_size,
      levels,
      desc_.depth_stencil.format,
      desc_.sample_count,
      VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | depthStencilUsage,
      desc_.debug_prefix + "::DepthStencil",
      create_flags
    );
  }

  /* Transition image layouts */
  auto cmd = context_ptr_->createTransientCommandEncoder(Context::TargetQueue::Transfer);
  {
    // Default image barrier.
    auto image_barrier = VkImageMemoryBarrier2{
      .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
      .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
      .subresourceRange = {
        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
        .baseMipLevel = 0u,
        .levelCount = 1u,
        .baseArrayLayer = 0u,
        .layerCount = desc_.array_size
      },
    };

    // Colors.
    cmd.transitionImages(use_msaa() ? resolves_ : colors_, image_barrier);

    // DepthStencil.
    if (depth_stencil_.valid()) {
      image_barrier.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
      image_barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT
                                                | VK_IMAGE_ASPECT_STENCIL_BIT
                                                ;
      cmd.transitionImages({ depth_stencil_ }, image_barrier);
    }
  }
  context_ptr_->finishTransientCommandEncoder(cmd);

  return true;
}

/* -------------------------------------------------------------------------- */
