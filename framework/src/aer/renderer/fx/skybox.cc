/* -------------------------------------------------------------------------- */

#include "aer/renderer/fx/skybox.h"

#include "aer/core/camera/camera.h"
#include "aer/scene/vertex_layout.h"
#include "aer/renderer/resources/mesh_utils.h"
#include "aer/platform/vulkan/command_encoder.h"
#include "aer/renderer/render_context.h"
#include "aer/renderer/pipeline.h"
#include "aer/renderer/fx/postprocess/compute/compute_fx.h" //
#include "aer/renderer/fx/postprocess/post_fx_pipeline.h"

/* -------------------------------------------------------------------------- */

void Skybox::init(RenderContext& context) {
  LOGD("- Initialize Skybox.");

  auto& sampler_pool = context.sampler_pool();
  context_ptr_ = &context;

  envmap_.init(context);

  /* Precalculate the BRDF LUT. */
  computeSpecularBRDFLookup();

  /* Internal sampler */
  sampler_LinearClampMipMap_ = sampler_pool.get({
    .magFilter = VK_FILTER_LINEAR,
    .minFilter = VK_FILTER_LINEAR,
    .mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR,
    .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
    .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
    .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
    .anisotropyEnable = VK_FALSE,
    .maxLod = VK_LOD_CLAMP_NONE,
  });

  /* Create the skybox geometry on the device. */
  {
    Geometry::MakeCube(cube_);

    auto cmd = context.createTransientCommandEncoder();

    vertex_buffer_ = cmd.createBufferAndUpload(
      cube_.vertices(),
      VK_BUFFER_USAGE_VERTEX_BUFFER_BIT
    );
    index_buffer_ = cmd.createBufferAndUpload(
      cube_.indices(),
      VK_BUFFER_USAGE_INDEX_BUFFER_BIT
    );

    context.finishTransientCommandEncoder(cmd);
    cube_.clearIndicesAndVertices();
  }

  /* Descriptor sets */
  {
    descriptor_set_layout_ = context.createDescriptorSetLayout({
      {
        .binding = shader_interop::skybox::kDescriptorSetBinding_Skybox_Sampler,
        .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .descriptorCount = 1u,
        .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
      },
    });

    descriptor_set_ = context.createDescriptorSet(descriptor_set_layout_, {
      {
        .binding = shader_interop::skybox::kDescriptorSetBinding_Skybox_Sampler,
        .type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .images = {
          {
            .sampler = sampler_LinearClampMipMap_, //
            .imageView = envmap_.image(Envmap::ImageType::Diffuse).view,
            .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
          }
        }
      }
    });
  }

  pipeline_layout_ = context.createPipelineLayout({
    .setLayouts = { descriptor_set_layout_ },
    .pushConstantRanges = {
      {
        .stageFlags = VK_SHADER_STAGE_VERTEX_BIT
                    | VK_SHADER_STAGE_FRAGMENT_BIT
                    ,
        .size = sizeof(PushConstant_t),
      }
    },
  });

  /* Create the render pipeline */
  {
    auto shader = context.createShaderModule(
      FRAMEWORK_COMPILED_SHADERS_DIR "skybox/skybox.slang"
    );

    /* Setup the graphics pipeline. */
    graphics_pipeline_ = context.createGraphicsPipeline(pipeline_layout_, {
      .vertex = {
        .module = shader.handle,
        .entryPoint = "vertexMain",
        .buffers = CreatePipelineVertexBufferDescriptors(cube_, {
          { Geometry::AttributeType::Position, shader_interop::skybox::kAttribLocation_Position },
        }),
      },
      .fragment = {
        .module = shader.handle,
        .entryPoint = "fragmentMain",
        .targets = {
          {
            .writeMask = VK_COLOR_COMPONENT_R_BIT
                       | VK_COLOR_COMPONENT_G_BIT
                       | VK_COLOR_COMPONENT_B_BIT
                       | VK_COLOR_COMPONENT_A_BIT
                       ,
          }
        },
      },
      .depthStencil = {
        .depthTestEnable = VK_TRUE,
        .depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL,
      },
      .primitive = {
        .topology = ToVkPrimitiveTopology(cube_.topology()),
        .cullMode = VK_CULL_MODE_NONE,
      }
    });

    context.releaseShaderModule(shader);
  }
}

// ----------------------------------------------------------------------------

void Skybox::release() {
  if (!context_ptr_) {
    return;
  }
  context_ptr_->destroyResources(
    specular_brdf_lut_,
    graphics_pipeline_,
    pipeline_layout_,
    descriptor_set_layout_,
    index_buffer_,
    vertex_buffer_
  );
  envmap_.release();
}

// ----------------------------------------------------------------------------

bool Skybox::setup(std::string_view hdr_filename) {
  if (!context_ptr_) {
    LOGW("Skybox not initialized.");
    return false;
  }

  if (!context_ptr_->features().maintenance5.maintenance5) {
    LOGW("Skybox IBLs requires the maintenance5 device extension.");
    return false;
  }

  setuped_ = envmap_.setup(hdr_filename);

  if (setuped_) {
    context_ptr_->descriptor_registry().updateSceneIBL(*this);
  }

  return setuped_;
}

// ----------------------------------------------------------------------------

void Skybox::update(Camera const& camera) {
  if (!is_valid()) {
    return;
  }

  /* Remove the translation part to keep the skybox centered on the camera. */
  auto const world_matrix = lina::remove_translation(
    context_ptr_->default_world_matrix()
  );

  // XR: the skybox is considered far enough not to need a stereoscopic view
  // (saves space in the push constant), so only the first eye is computed.
  uint32_t const eyes_count = 1u;

  for (uint32_t i = 0; i < eyes_count; ++i) {
    auto const view = lina::remove_translation(camera.view(i));
    push_constant_.mvpMatrix[i] = lina::mul(
      lina::mul(camera.proj(i), view),
      world_matrix
    );
  }
}

// ----------------------------------------------------------------------------

void Skybox::render(RenderPassEncoder const& pass) const {
  if (!is_valid()) {
    return;  // no warning, the Renderer may call this every frame
  }

  constexpr VkShaderStageFlags kStages = VK_SHADER_STAGE_VERTEX_BIT
                                       | VK_SHADER_STAGE_FRAGMENT_BIT;

  pass.bindPipeline(graphics_pipeline_);
  pass.bindDescriptorSet(descriptor_set_, kStages);
  pass.pushConstant(push_constant_, kStages);

  pass.bindVertexBuffer(vertex_buffer_);
  pass.bindIndexBuffer(index_buffer_, ToVkIndexType(cube_.index_format()));
  pass.drawIndexed(cube_.index_count());
}

// ----------------------------------------------------------------------------

void Skybox::computeSpecularBRDFLookup() {
  class IntegrateBRDF final : public ComputeFx {
    const uint32_t kNumSamples{ 1024u };

    PushConstant_t push_constant_{
      .numSamples = kNumSamples,
    };

    bool resize(VkExtent2D const dimension) final {
      if (!ComputeFx::resize(dimension)) {
        return false;
      }

      push_constant_.mapResolution = dimension.width;

      images_ = {
        context_ptr_->createImage2D(
          push_constant_.mapResolution,
          push_constant_.mapResolution,
          VK_FORMAT_R16G16_SFLOAT,
            VK_IMAGE_USAGE_SAMPLED_BIT
          | VK_IMAGE_USAGE_STORAGE_BIT,
          "Skybox::SpecularBRDF_lut"
        )
      };

      return true;
    }

    void setup(VkExtent2D const dimension) final {
      ComputeFx::setup(dimension);

      context_ptr_->updateDescriptorSet(descriptor_set_, {
        {
          .binding = kDefaultStorageImageBindingOutput,
          .type = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
          .images = { {
            .imageView = images_[0].view,
            .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
          } },
        }
      });
    }

    std::string shader_name() const final {
      return FRAMEWORK_COMPILED_SHADERS_DIR "skybox/integrate_brdf.slang";
    }

    std::vector<VkPushConstantRange> push_constant_ranges() const final {
      return {
        {
          .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
          .size = sizeof(push_constant_),
        }
      };
    }

    void pushConstant(GenericCommandEncoder const &cmd) const final {
      cmd.pushConstant(
        push_constant_, pipeline_layout_, VK_SHADER_STAGE_COMPUTE_BIT
      );
    }

    void releaseImagesAndBuffers() final {
      // Left empty to prevent the output image to be destroyed.
    }
  };

  TPostFxPipeline<IntegrateBRDF> brdf_pipeline{};
  brdf_pipeline.init(*context_ptr_);
  brdf_pipeline.setup({ kBRDFLutResolution, kBRDFLutResolution });

  auto const& cmd = context_ptr_->createTransientCommandEncoder(Context::TargetQueue::Compute);
  {
    brdf_pipeline.execute(cmd);
  }
  context_ptr_->finishTransientCommandEncoder(cmd);

  specular_brdf_lut_ = brdf_pipeline.image_output();
  brdf_pipeline.release();

  LOG_TODO("computeSpecularBRDFLookup: Calculate mip maps");
}

/* -------------------------------------------------------------------------- */