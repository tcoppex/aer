/* -------------------------------------------------------------------------- */
//
//    Video Player
//
//  Stream a video in XR on either a quad composition layer or on stereo
//   equirectangular composition layers (one per eyes).
//
//
//  Right:  A recenter,
//          B recenter + tilt,
//          thumbstick click pause,
//          trigger click change projection (quad / stereo equirectangular)
//          stick left/right -/+ 3s, stick up/down tilt.
//
//  Left:   X passthrough,
//          Y reset view,
//          stick left/right turn, stick up/down zoom.
//
/* -------------------------------------------------------------------------- */

#include "aer/application.h"

#include <algorithm>
#include <chrono>
#include <optional>
#include <mutex>

#include <android/hardware_buffer.h>
#include <media/NdkImage.h>
#include <jni.h>

#include "audio_player.h"
#include "video_decoder.h"

namespace shader_interop {
#include "../shaders/interop.h"
}

/* -------------------------------------------------------------------------- */

// Native code interop

// Note
// content:// URIs can only be opened from Java, which hands us a file descriptor
// rather than a path. Video and audio need one each as they are read on
// separate threads and a single descriptor would share its read offset.
struct VideoRequest {
  MediaSource video{};
  MediaSource audio{};
};

static std::mutex g_request_mutex;
static std::optional<VideoRequest> g_request;

extern "C" JNIEXPORT void JNICALL
Java_cc_polysfaer_vkframework_samples_video_1player_MainActivity_nativeSetSource(
  JNIEnv* env, jobject, jstring url, jint video_fd, jint audio_fd
) {
  char const* chars = env->GetStringUTFChars(url, nullptr);
  std::string const str{ chars };
  env->ReleaseStringUTFChars(url, chars);

  std::lock_guard lock(g_request_mutex);
  g_request = VideoRequest{ { str, video_fd }, { str, audio_fd } };
}

/* -------------------------------------------------------------------------- */

class VideoPlayerSample final : public Application {
 private:
  static constexpr char kVideoURL[]{
    // stereo 180, use two equirect layer
    "https://s3.deovr.com/videos/h265/100_1920p.mp4"

    // non stereo, use a single quad layer
    // "https://video.blender.org/object-storage/web_videos/bf1f3fb5-b119-4f9f-9930-8e20e892b898-360.mp4"
  };

  static constexpr int64_t kSkipTimeMs{ 10'000'000 };

  static constexpr VkFormat kVideoTargetFormat{ VK_FORMAT_R8G8B8A8_SRGB };

 public:
  AppSettings settings() const noexcept final {
    AppSettings S{};
    S.renderer.color_format = VK_FORMAT_R8G8B8A8_UNORM;
    return S;
  }

  bool setup() final {
    renderer_.set_clear_color(vec4(0.85f, 0.55f, 0.65f, 0.25f));
    renderer_.set_foveated_rendering_enabled(false);
    return true;
  }

  void release() final {
    audio_.stop();
    releaseVideoFrame(true);
    video_.decoder.stop();
    context_.destroyResources(
      descriptor_set_layout_,
      pipeline_layout_,
      graphics_pipeline_
    );
    context_.releaseFrameResources(video_frame_handler_.frames);
    video_swapchain_.reset();
  }

  void update(float dt) final {
    openRequestedVideo();

    handleControls(dt);

    // Pause until the first frame is shown, when the headset is removed
    // or when the system menu is open.
    playback_.set_paused(
        !has_video_content_
      || user_paused_
      || !xr_->isSessionFocused()
    );

    // Only redraw the swapchain when the video has a new frame.
    if (acquireVideoFrame()) {
      renderVideoFrame();
    }

    if (has_video_content_) {
      pushVideoLayers();
    }
  }

 private:
  // ------------------------------------------------
  // -- Setup --
  // ------------------------------------------------

  void openRequestedVideo() {
    std::optional<VideoRequest> request;
    {
      std::lock_guard lock(g_request_mutex);
      request.swap(g_request);
    }
    if (!request) {
      return;
    }

    auto &[video, audio] = *request;
    if (video.fd < 0 && video.url.empty()) {
      video.url = audio.url = kVideoURL;
    }

    if (!openVideo(video, audio)) {
      audio_.stop();
      video_.decoder.stop();
    }
  }

  [[nodiscard]]
  bool openVideo(MediaSource const& video, MediaSource const& audio) {
    audio_.start(audio, &playback_);

    if (!video_.decoder.start(video, &playback_)) {
      LOGE("Video decoder start failed.");
      return false;
    }

    video_swapchain_ = xr_->createCompositionSwapchain(
      video_.decoder.width(), video_.decoder.height()
    );
    if (!video_swapchain_) {
      LOGE("failed to create video swapchain");
      return false;
    }
    video_swapchain_ptr_ = video_swapchain_.get();

    video_frame_handler_ = {
      .swapchain_pptr = &video_swapchain_ptr_,
      .frames = context_.createFrameResources(
        *video_swapchain_,
        {
          .colors = {{
            .format = kVideoTargetFormat,
            .clear_value = {{ 0.0f, 0.0f, 0.0f, 1.0f }}
          }},
          .depth_stencil = {
            .format = context_.default_depth_stencil_format(),
          },
          .size = { video_.decoder.width(), video_.decoder.height() },
          .array_size = 1u,
          .sample_count = VK_SAMPLE_COUNT_1_BIT,
          .debug_prefix = "Video_CompositionLayer_RT",
        }
      ),
    };

    return true;
  }

  void createVideoPipeline() {
    LOG_CHECK(video_.sampler != VK_NULL_HANDLE);

    uint32_t const kDescSetVideoBinding = 1u;
    descriptor_set_layout_ = context_.createDescriptorSetLayout(
      {
        {
          .binding = kDescSetVideoBinding,
          .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
          .descriptorCount = 1u,
          .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
          .pImmutableSamplers = &video_.sampler,
          .bindingFlags =
              VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT
            | VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT
            | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT,
        }
      },
      VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT
    );

    descriptor_set_ = context_.createDescriptorSet(descriptor_set_layout_);

    pipeline_layout_ = context_.createPipelineLayout({
      .setLayouts = { descriptor_set_layout_ },
      .pushConstantRanges = {
        {
          .stageFlags = VK_SHADER_STAGE_VERTEX_BIT,
          .size = sizeof(shader_interop::PushConstant),
        }
      },
    });

    auto const shader = context_.createShaderModule(SAMPLE_SPIRV_DIR, "main.slang");

    graphics_pipeline_ = context_.createGraphicsPipeline(
      pipeline_layout_,
      {
        .offscreenSingleView = true,
        .vertex = {
          .module = shader.handle,
          .entryPoint = "vertexMain",
        },
        .fragment = {
          .module = shader.handle,
          .entryPoint = "fragmentMain",
          .targets = {
            {
              .format = kVideoTargetFormat,
              .writeMask = VK_COLOR_COMPONENT_R_BIT
                         | VK_COLOR_COMPONENT_G_BIT
                         | VK_COLOR_COMPONENT_B_BIT
                         | VK_COLOR_COMPONENT_A_BIT
                         ,
            }
          },
        },
        .primitive = {
          .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
        }
      }
    );

    context_.releaseShaderModule(shader);
  }

  [[nodiscard]]
  bool acquireVideoFrame() {
    auto &frame = video_.frame;

    AImage *img = nullptr;
    auto hw_buffer = video_.decoder.acquireLatestFrame(&img);
    if (!hw_buffer || !img) {
      return false;
    }

    context_.deviceWaitIdle();
    releaseVideoFrame();
    frame.android_image = img;

    if (!importHardwareBufferToVulkan(hw_buffer)) {
      LOGE("importHardwareBufferToVulkan returned false");
      return false;
    }

    if (descriptor_set_ == VK_NULL_HANDLE) {
      createVideoPipeline();
    }

    context_.updateDescriptorSet(descriptor_set_, {{
      .binding = 1u,
      .type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
      .images = {
        {
          .imageView = frame.view,
          .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        }
      }
    }});

    return true;
  }

  void releaseVideoFrame(bool releaseAll = false) {
    auto const device = context_.device();

    auto &frame = video_.frame;
    if (frame.android_image != nullptr) {
      vkDestroyImageView(device, frame.view, nullptr);
      vkDestroyImage(device, frame.image, nullptr);
      vkFreeMemory(device, frame.memory, nullptr);
      video_.decoder.releaseImage(frame.android_image);
      frame = {};
    }

    if (releaseAll) {
      if (video_.sampler != VK_NULL_HANDLE) {
        vkDestroySampler(device, video_.sampler, nullptr);
      }
      if (video_.ycbcr_conversion != VK_NULL_HANDLE) {
        vkDestroySamplerYcbcrConversion(device, video_.ycbcr_conversion, nullptr);
      }
    }
  }

  [[nodiscard]]
  bool importHardwareBufferToVulkan(AHardwareBuffer* hw_buffer) {
    VkDevice const device = context_.device();
    auto &frame = video_.frame;

    if (!hw_buffer) {
      LOGE("importHardwareBufferToVulkan: android hw buffer is empty!");
      return false;
    }

    if (!video_.getAndroidHardwareBufferPropertiesANDROID) {
      video_.getAndroidHardwareBufferPropertiesANDROID = reinterpret_cast<PFN_vkGetAndroidHardwareBufferPropertiesANDROID>(
        vkGetDeviceProcAddr(device, "vkGetAndroidHardwareBufferPropertiesANDROID")
      );
      if (!video_.getAndroidHardwareBufferPropertiesANDROID) {
        LOGE("importHardwareBufferToVulkan: vkGetAndroidHardwareBufferPropertiesANDROID not found");
        return false;
      }
    }

    // Buffer size & visible area.
    AHardwareBuffer_Desc buffer_desc{};
    AHardwareBuffer_describe(hw_buffer, &buffer_desc);
    uint32_t const width  = buffer_desc.width;
    uint32_t const height = buffer_desc.height;

    // ----------------------------
    AImageCropRect crop{};
    if ( (AImage_getCropRect(frame.android_image, &crop) != AMEDIA_OK)
      || (crop.right <= crop.left) || (crop.bottom <= crop.top))
    {
      crop = {
        0, 0,
        static_cast<int32_t>(video_.decoder.width()),
        static_cast<int32_t>(video_.decoder.height())
      };
    }
    push_constant_.uvTransform = vec4(
      static_cast<float>(crop.right - crop.left) / static_cast<float>(width),
      static_cast<float>(crop.bottom - crop.top) / static_cast<float>(height),
      static_cast<float>(crop.left) / static_cast<float>(width),
      static_cast<float>(crop.top) / static_cast<float>(height)
    );
    // ----------------------------

    // Retrieve the video format.
    auto fmt_properties = VkAndroidHardwareBufferFormatPropertiesANDROID{
      .sType = VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_FORMAT_PROPERTIES_ANDROID,
      .pNext = nullptr,
    };
    auto properties = VkAndroidHardwareBufferPropertiesANDROID{
      .sType = VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID,
      .pNext = &fmt_properties,
    };
    auto const res_props = video_.getAndroidHardwareBufferPropertiesANDROID(
      device, hw_buffer, &properties
    );
    if (res_props != VK_SUCCESS) {
      LOGE("importHardwareBufferToVulkan: Failed to get hardware buffer properties: {}", (uint32_t)res_props);
      return false;
    }

    bool const has_external_format = (fmt_properties.externalFormat != 0);

    VkFormat vk_format = has_external_format ? VK_FORMAT_UNDEFINED
                                             : fmt_properties.format
                                             ;
    if (!has_external_format && vk_format == VK_FORMAT_UNDEFINED) {
      vk_format = VK_FORMAT_R8G8B8A8_UNORM;
    }

    bool const is_yuv = has_external_format
                    || (vk_format == VK_FORMAT_G8_B8R8_2PLANE_420_UNORM)
                    || (vk_format == VK_FORMAT_G8_B8_R8_3PLANE_420_UNORM)
                    || (vk_format == VK_FORMAT_G8_B8R8_2PLANE_422_UNORM)
                    || (vk_format == VK_FORMAT_G8_B8_R8_3PLANE_422_UNORM)
                    ;

    auto const external_format = VkExternalFormatANDROID{
      .sType = VK_STRUCTURE_TYPE_EXTERNAL_FORMAT_ANDROID,
      .pNext = nullptr,
      .externalFormat = fmt_properties.externalFormat,
    };

    // Create Image.
    {
      auto const external_image_info = VkExternalMemoryImageCreateInfo{
        .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
        .pNext = has_external_format ? &external_format : nullptr,
        .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID,
      };
      auto const image_info = VkImageCreateInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .pNext = &external_image_info,
        .flags = 0,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = vk_format,
        .extent = { width, height, 1 },
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_SAMPLED_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
      };
      auto const res_image = vkCreateImage(
        device, &image_info, nullptr, &frame.image
      );
      if (res_image != VK_SUCCESS) {
        LOGE("importHardwareBufferToVulkan: Failed to create image: {}", (uint32_t)res_image);
        vkFreeMemory(device, frame.memory, nullptr);
        frame.memory = VK_NULL_HANDLE;
        return false;
      }
    }

    // Alloc memory.
    {
      auto const import_info = VkImportAndroidHardwareBufferInfoANDROID{
        .sType = VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID,
        .pNext = nullptr,
        .buffer = hw_buffer,
      };
      uint32_t memory_type_index = context_.findMemoryType(
        properties.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT
      );
      if (memory_type_index == UINT32_MAX) {
        memory_type_index = context_.findMemoryType(properties.memoryTypeBits, 0);
      }
      if (memory_type_index == UINT32_MAX) {
        LOGE("importHardwareBufferToVulkan: Failed to find any suitable memory type.");
        return false;
      }

      auto const alloc_info = VkMemoryAllocateInfo{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .pNext = &import_info,
        .allocationSize = properties.allocationSize,
        .memoryTypeIndex = memory_type_index,
      };
      auto const res_alloc = vkAllocateMemory(
        device, &alloc_info, nullptr, &frame.memory
      );
      if (res_alloc != VK_SUCCESS || frame.memory == VK_NULL_HANDLE) {
        LOGE("importHardwareBufferToVulkan: Failed to allocate memory: {}", (uint32_t)res_alloc);
        return false;
      }
    }

    // Bind memory.
    {
      auto const res_bind = vkBindImageMemory(device, frame.image, frame.memory, 0);
      if (res_bind != VK_SUCCESS) {
        LOGE("importHardwareBufferToVulkan: Failed to bind image memory: {}", (uint32_t)res_bind);
        vkDestroyImage(device, frame.image, nullptr);
        vkFreeMemory(device, frame.memory, nullptr);
        frame.image = VK_NULL_HANDLE;
        frame.memory = VK_NULL_HANDLE;
        return false;
      }
    }

    // -----

    // Create the sampler (with YUV conversion when needed).
    if (video_.sampler == VK_NULL_HANDLE) {
      if (is_yuv) {
        VkSamplerYcbcrConversionCreateInfo ycbcr_create_info{
          .sType = VK_STRUCTURE_TYPE_SAMPLER_YCBCR_CONVERSION_CREATE_INFO,
          .pNext = has_external_format ? &external_format : nullptr,
          .format = vk_format,
          .ycbcrModel = fmt_properties.suggestedYcbcrModel,
          .ycbcrRange = fmt_properties.suggestedYcbcrRange,
          .components = fmt_properties.samplerYcbcrConversionComponents,
          .xChromaOffset = fmt_properties.suggestedXChromaOffset,
          .yChromaOffset = fmt_properties.suggestedYChromaOffset,
          .chromaFilter = VK_FILTER_LINEAR,
          .forceExplicitReconstruction = VK_FALSE,
        };

        VkResult const ycbcr_result = vkCreateSamplerYcbcrConversion(
          device,
          &ycbcr_create_info,
          nullptr,
          &video_.ycbcr_conversion
        );
        video_.ycbcr_info.conversion = video_.ycbcr_conversion;

        if (ycbcr_result != VK_SUCCESS) {
          LOGE("vkCreateSamplerYcbcrConversion failed: {}", (uint32_t)ycbcr_result);
          return false;
        }
      }

      auto const sampler_info = VkSamplerCreateInfo{
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .pNext = is_yuv ? &video_.ycbcr_info : nullptr,
        .magFilter = VK_FILTER_LINEAR,
        .minFilter = VK_FILTER_LINEAR,
        .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .mipLodBias = 0.0f,
        .anisotropyEnable = VK_FALSE,
        .compareEnable = VK_FALSE,
        .minLod = 0.0f,
        .maxLod = 0.0f,
        .borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK,
        .unnormalizedCoordinates = VK_FALSE,
      };
      auto const sampler_result = vkCreateSampler(
        device,
        &sampler_info,
        nullptr,
        &video_.sampler
      );
      if (sampler_result != VK_SUCCESS) {
        LOGE("vkCreateSampler failed: {}", (uint32_t)sampler_result);
        vkDestroySamplerYcbcrConversion(
          device, video_.ycbcr_conversion, nullptr
        );
        video_.ycbcr_conversion = VK_NULL_HANDLE;
        return false;
      }
    }

    auto const view_info = VkImageViewCreateInfo{
      .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
      .pNext = (is_yuv && (video_.ycbcr_conversion != VK_NULL_HANDLE)) ? &video_.ycbcr_info : nullptr,
      .image = frame.image,
      .viewType = VK_IMAGE_VIEW_TYPE_2D,
      .format = vk_format,
      .subresourceRange = {
        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
        .baseMipLevel = 0,
        .levelCount = 1,
        .baseArrayLayer = 0,
        .layerCount = 1,
      },
    };
    auto const image_view_result = vkCreateImageView(
      device, &view_info, nullptr, &frame.view
    );

    return (VK_SUCCESS == image_view_result);
  }

  // ------------------------------------------------
  // -- Rendering --
  // ------------------------------------------------

  void renderVideoFrame() {
    auto &cmd = renderer_.beginFrame(&video_frame_handler_);
    {
      auto pass = cmd.beginRendering();
      {
        pass.bindPipeline(graphics_pipeline_);
        pass.bindDescriptorSet(descriptor_set_,
          VK_SHADER_STAGE_FRAGMENT_BIT
        );
        pass.pushConstant(push_constant_, VK_SHADER_STAGE_VERTEX_BIT);
        pass.draw(3);
      }
      cmd.endRendering();
    }
    has_video_content_ |= renderer_.endFrame();
  }

  void pushVideoLayers() {
    if (use_quad_projection_) {
      pushQuadLayer();
    } else {
      pushEquirectLayers();
    }
  }

  void pushQuadLayer() {
    xr_->pushCompositionLayer({.quad =
      {
        .type = XR_TYPE_COMPOSITION_LAYER_QUAD,
        .layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT,
        .space = xr_->get_space(XRSpaceId::Head),
        .subImage = {
          .swapchain = video_swapchain_->handle(),
          .imageRect = video_swapchain_->rect(),
          .imageArrayIndex = 0
        },
        .pose = {
          .orientation = {0.0f, 0.0f, 0.0f, 1.0f},
          .position = {0.0f, 0.0f, -1.0f}
        },
        .size = {0.8f, 0.45f},
      }
    });
  }

  void pushEquirectLayers() {
    auto const full = video_swapchain_->rect();
    int32_t const half_width = full.extent.width / 2;

    float const crop = 1.0f / std::max(zoom_, 1.0f);
    float const span = std::min(zoom_, 1.0f);
    auto const crop_w = static_cast<int32_t>(half_width * crop);
    auto const crop_h = static_cast<int32_t>(full.extent.height * crop);

    float const sy = std::sin(0.5f * yaw_),   cy = std::cos(0.5f * yaw_);
    float const sp = std::sin(0.5f * pitch_), cp = std::cos(0.5f * pitch_);
    XrQuaternionf const orientation{cy * sp, sy * cp, -sy * sp, cy * cp};

    for (uint32_t eye = 0u; eye < 2u; ++eye) {
      int32_t const eye_offset = static_cast<int32_t>(eye) * half_width;

      xr_->pushCompositionLayer({.equirect = {
        .type = XR_TYPE_COMPOSITION_LAYER_EQUIRECT2_KHR,
        .space = xr_->get_space(XRSpaceId::Local), // world locked, not Head
        .eyeVisibility = (eye == 0u) ? XR_EYE_VISIBILITY_LEFT
                                     : XR_EYE_VISIBILITY_RIGHT,
        .subImage = {
          .swapchain = video_swapchain_->handle(),
          .imageRect = {
            .offset = { eye_offset + (half_width - crop_w) / 2,
                        (full.extent.height - crop_h) / 2 },
            .extent = { crop_w, crop_h },
          },
          .imageArrayIndex = 0
        },
        .pose = {
          .orientation = orientation,
          .position = {0.0f, 0.0f, 0.0f}
        },
        .radius = 0.0f, // infinite sphere
        .centralHorizontalAngle = lina::kPi * span,
        .upperVerticalAngle = + lina::kHalfPi * span,
        .lowerVerticalAngle = - lina::kHalfPi * span,
      }});
    }
  }

  // ------------------------------------------------
  // -- Controls --
  // ------------------------------------------------

  void handleControls(float dt) {
    auto const& input = xr_->frame_control_state();

    if (input.button_trigger[XRSide::Right]) {
      use_quad_projection_ = !use_quad_projection_;
    }
    if (input.button_thumbstick[XRSide::Right]) {
      user_paused_ = !user_paused_;
    }
    if (input.button_a) {
      recenter(false);
    }
    if (input.button_b) {
      recenter(true);
    }
    if (input.button_y) {
      yaw_ = pitch_ = 0.0f;
      zoom_ = 1.0f;
    }
    if (input.button_x) {
      passthrough_ = !passthrough_;
      renderer_.set_clear_color(vec4(0.0f, 0.0f, 0.0f, passthrough_ ? 0.0f : 1.0f));
    }

    auto const deadzone = [](float v) {
      return (std::abs(v) < 0.2f) ? 0.0f : v;
    };
    auto const right = input.joystick[XRSide::Right];
    auto const left = input.joystick[XRSide::Left];

    // One seek per push of the stick.
    if (seek_armed_ && std::abs(right.x) > 0.7f) {
      playback_.seek_relative(((right.x > 0.0f) ? +1 : -1) * kSkipTimeMs);
      seek_armed_ = false;
    } else if (std::abs(right.x) < 0.3f) {
      seek_armed_ = true;
    }

    // Ignore the vertical axis while seeking.
    if (std::abs(right.x) < 0.5f) {
      pitch_ = std::clamp(
        pitch_ - deadzone(right.y) * dt, -lina::kHalfPi, +lina::kHalfPi
      );
    }
    yaw_ -= deadzone(left.x) * dt;
    zoom_ = std::clamp(zoom_ + deadzone(left.y) * 0.5f * dt, 0.7f, 1.6f);
  }

  void recenter(bool with_tilt) {
    auto const& input = xr_->frame_control_state();
    auto const location = xrutils::SpaceLocationVelocity(
      xr_->get_space(XRSpaceId::Head),
      xr_->get_space(XRSpaceId::Local),
      input.state.predictedDisplayTime
    ).first;
    if (!xrutils::IsSpaceLocationValid(location)) {
      return;
    }
    auto const q = location.pose.orientation;

    yaw_ = std::atan2(2.0f * (q.x*q.z + q.w*q.y),
                      1.0f - 2.0f * (q.x*q.x + q.y*q.y));
    pitch_ = with_tilt
      ? std::asin(std::clamp(2.0f * (q.w*q.x - q.y*q.z), -1.0f, 1.0f))
      : 0.0f;
  }

 private:
  std::shared_ptr<OpenXRSwapchain> video_swapchain_{};
  SwapchainInterface *video_swapchain_ptr_{};
  Renderer::FrameHandler video_frame_handler_{};
  bool has_video_content_{};

  PlaybackControl playback_{};
  AudioPlayer audio_{};

  bool use_quad_projection_{false};
  bool user_paused_{};
  bool seek_armed_{true};
  bool passthrough_{};
  float yaw_{};
  float pitch_{};
  float zoom_{1.0f};

  // --------------

  struct Video {
    VideoDecoder decoder{};

    VkSamplerYcbcrConversionInfo ycbcr_info{
      .sType = VK_STRUCTURE_TYPE_SAMPLER_YCBCR_CONVERSION_INFO,
      .pNext = nullptr,
    };
    VkSamplerYcbcrConversion ycbcr_conversion{VK_NULL_HANDLE};
    VkSampler sampler{VK_NULL_HANDLE};

    struct Frame {
      AImage* android_image{};

      VkImage image{VK_NULL_HANDLE};
      VkDeviceMemory memory{VK_NULL_HANDLE};
      VkImageView view{VK_NULL_HANDLE};
    } frame{};

    PFN_vkGetAndroidHardwareBufferPropertiesANDROID getAndroidHardwareBufferPropertiesANDROID{};
  } video_;

  // --------------

  VkDescriptorSetLayout descriptor_set_layout_{VK_NULL_HANDLE};
  VkDescriptorSet descriptor_set_{VK_NULL_HANDLE};

  VkPipelineLayout pipeline_layout_{VK_NULL_HANDLE};
  Pipeline graphics_pipeline_{};
  shader_interop::PushConstant push_constant_{};
};

// ----------------------------------------------------------------------------

ENTRY_POINT(VideoPlayerSample)

/* -------------------------------------------------------------------------- */
