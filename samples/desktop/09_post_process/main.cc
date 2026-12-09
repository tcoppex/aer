/* -------------------------------------------------------------------------- */
//
//    09 - post processing
//
//  Where we stay in image space to improve our rendering.
//
//  A single glTF model is drawn by a custom pass (SceneFx) into two render
//  targets (color + data), then a chain of image-space effects turns them
//  into a toon-shaded image with outlines.
//
/* -------------------------------------------------------------------------- */

#include "aer/application.h"
#include "aer/core/camera/arcball_controller.h"
#include "aer/renderer/fx/postprocess/post_fx_pipeline.h"
#include "aer/renderer/fx/postprocess/compute/impl/depth_minmax.h"
#include "aer/renderer/fx/postprocess/fragment/impl/normaldepth_edge.h"
#include "aer/renderer/fx/postprocess/fragment/impl/object_edge.h"

namespace shader_interop {
#include "shaders/interop.h"
}

/* -------------------------------------------------------------------------- */

/**
 * Simple render pass for a glTF asset, creating two texture outputs :
 *  - RGBA_32F Color Texture,
 *  - RGBA_32F Data Texture (XY Normal + Z Depth + W ObjectId).
 *
 * The asset is drawn straight from the GpuPool : it is *not* part of the
 * scene tree, so the model transform is fully driven by this pass.
**/
class SceneFx final : public RenderTargetFx {
 private:
  static constexpr uint32_t kMaxNumTextures = 128u;

  /* The helmet albedo is the first texture of its asset (see `bindTextures`). */
  static constexpr uint32_t kAlbedoTextureIndex = 0u;

 public:
  void setup(VkExtent2D const dimension) final {
    RenderTargetFx::setup(dimension);

    uniform_buffer_ = context_ptr_->createBuffer(
      sizeof(uniforms_),
        VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT
      | VK_BUFFER_USAGE_TRANSFER_DST_BIT
    );

    context_ptr_->updateDescriptorSet(descriptor_set_, {
      {
        .binding = shader_interop::kDescriptorSetBinding_UniformBuffer,
        .type    = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
        .buffers = { { uniform_buffer_.buffer } },
      }
    });
  }

  void release() final {
    context_ptr_->destroyBuffer(uniform_buffer_);
    RenderTargetFx::release();
  }

  /* Select the asset to draw.
   *
   * `root_local` is the local transform of the asset root node : the asset is
   * drawn directly on device so nothing applies it for us. */
  void setAsset(GpuPool const& pool, AssetHandle handle, mat4 const& root_local) {
    gpu_pool_   = &pool;
    asset_      = pool.find(handle);
    root_local_ = root_local;

    LOG_CHECK(asset_ != nullptr);
    bindTextures();
  }

  /* Rotation applied on top of the asset root transform. */
  void setWorldMatrix(mat4 const& world) { world_matrix_ = world; }

  void setCamera(Camera const& camera) {
    push_constant_.cameraPosition = camera.position();
    push_constant_.viewMatrix     = camera.view();
  }

  void setProjectionMatrix(mat4 const& projection) {
    uniforms_.scene.projectionMatrix = projection;
    context_ptr_->transientUploadBuffer(
      &uniforms_, sizeof(uniforms_), uniform_buffer_
    );
  }

 protected:
  std::string shader_name() const final {
    return SAMPLE_SPIRV_DIR "main.slang";
  }

  /* Same slang file for both stages (no fullscreen-triangle vertex shader). */
  std::string vertex_shader_name() const final {
    return shader_name();
  }

  void createRenderTarget(VkExtent2D const dimension) final {
    render_target_ = context_ptr_->createRenderTarget({
      .colors = {
        {
          .format = VK_FORMAT_R32G32B32A32_SFLOAT,
          .clear_value = {{ 0.67f, 0.82f, 0.69f, 0.0f }}
        },
        {
          .format = VK_FORMAT_R32G32B32A32_SFLOAT,
          .clear_value = {{ 0.0f, 0.0f, -1.0f, 0.0f }}
        },
      },
      .depth_stencil = { VK_FORMAT_D24_UNORM_S8_UINT },
      .size = dimension,
      .sample_count = VK_SAMPLE_COUNT_1_BIT,
    });
  }

  DescriptorSetLayoutParamsBuffer descriptor_set_layout_params() const final {
    return {
      {
        .binding = shader_interop::kDescriptorSetBinding_UniformBuffer,
        .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
        .descriptorCount = 1u,
        .stageFlags = VK_SHADER_STAGE_VERTEX_BIT,
        .bindingFlags = VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT
                      | VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT
                      | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT
      },
      {
        .binding = shader_interop::kDescriptorSetBinding_Scene_Textures,
        .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .descriptorCount = kMaxNumTextures,
        .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
        .bindingFlags = VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT,
      }
    };
  }

  std::vector<VkPushConstantRange> push_constant_ranges() const final {
    return {
      {
        .stageFlags = kPushConstantStages,
        .size = sizeof(push_constant_),
      }
    };
  }

  void pushConstant(GenericCommandEncoder const &cmd) const final {
    cmd.pushConstant(push_constant_, pipeline_layout_, kPushConstantStages);
  }

  GraphicsPipelineDescriptor_t graphics_pipeline_descriptor(
    std::vector<backend::ShaderModule> const& shaders
  ) const final {
    return {
      .dynamicStates = {
        VK_DYNAMIC_STATE_VERTEX_INPUT_EXT,
        VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY,
      },
      .vertex = {
        .module = shaders[0u].handle,
        .entryPoint = "vertexMain",
      },
      .fragment = {
        .module = shaders[1u].handle,
        .entryPoint = "fragmentMain",
        .targets = {
          { .format = render_target_->resolve_attachment(0).format },
          { .format = render_target_->resolve_attachment(1).format }
        },
      },
      .depthStencil = {
        .depthTestEnable = VK_TRUE,
        .depthWriteEnable = VK_TRUE,
        .depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL,
      },
      .primitive = {
        .cullMode = VK_CULL_MODE_BACK_BIT,
      },
      .multisample = {
        .sampleCount = render_target_->sample_count(),
      }
    };
  }

  void draw(RenderPassEncoder const& pass) const final {
    LOG_CHECK(asset_ != nullptr);

    /* Constant for the whole asset. */
    push_constant_.model.worldMatrix = lina::mul(world_matrix_, root_local_);
    push_constant_.model.albedo_texture_index = kAlbedoTextureIndex;

    /* Each submesh gets its own id, used by the object-edge pass. */
    uint32_t object_id = 0u;

    for (auto const& mesh : asset_->meshes) {
      pass.setPrimitiveTopology(mesh.topology);

      for (auto const& submesh : mesh.submeshes) {
        push_constant_.model.material_index = submesh.asset_material_index;
        push_constant_.model.instance_index = object_id++;
        pushConstant(pass);

        pass.bindAndDraw(
          submesh.draw_descriptor,
          gpu_pool_->vertex_buffer(),
          gpu_pool_->index_buffer()
        );
      }
    }
  }

 private:
  static constexpr VkShaderStageFlags kPushConstantStages
    = VK_SHADER_STAGE_VERTEX_BIT
    | VK_SHADER_STAGE_FRAGMENT_BIT
    ;

  /* Expose the asset textures to the shader through the sampler atlas. */
  void bindTextures() {
    auto const& sampler = context_ptr_->sampler_pool().default_sampler();
    auto const& images  = gpu_pool_->images();

    std::vector<VkDescriptorImageInfo> infos{};
    infos.reserve(asset_->texture_count);

    for (uint32_t i = 0u; i < asset_->texture_count; ++i) {
      infos.push_back({
        .sampler     = sampler,
        .imageView   = images.at(asset_->first_texture + i).view,
        .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
      });
    }

    context_ptr_->updateDescriptorSet(descriptor_set_, {
      {
        .binding = shader_interop::kDescriptorSetBinding_Scene_Textures,
        .type    = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .images  = std::move(infos)
      }
    });
  }

 private:
  GpuPool const* gpu_pool_{};
  DeviceAsset const* asset_{};

  mat4 root_local_{lina::identity};
  mat4 world_matrix_{lina::identity};

  shader_interop::UniformData uniforms_{};
  backend::Buffer uniform_buffer_{};
  mutable shader_interop::PushConstant push_constant_{};
};

// ----------------------------------------------------------------------------

/**
 * Toon post-processing pipeline : SceneFx is the entry point, its two outputs
 * feed edge detection passes, then a final composition stage.
 *
 *   SceneFx ─┬─ color ───────────────────────────────┐
 *            └─ data ─┬─ DepthMinMax ─┐               │
 *                     ├─ NormalDepthEdge ─────────────┼─ ToonComposition
 *                     └─ ObjectEdge ──────────────────┘
**/
class ToonFxPipeline final : public TPostFxPipeline<SceneFx> {
 public:
  class ToonComposition final : public RenderTargetFx {
    std::string shader_name() const final {
      return SAMPLE_SPIRV_DIR "toon.slang";
    }
  };

 public:
  void init(RenderContext const& context) final {
    auto const scene = entry_fx();
    enum { kColor = 0u, kData = 1u };

    auto const depth_minmax = add<fx::compute::DepthMinMax>({
      .images  = { {scene, kData} },
    });

    auto const normaldepth_edge = add<fx::frag::NormalDepthEdge>({
      .images  = { {scene, kData} },
      .buffers = { {depth_minmax, 0u} },
    });

    auto const object_edge = add<fx::frag::ObjectEdge>({
      .images  = { {scene, kData} },
    });

    add<ToonComposition>({
      .images = {
        {scene,            kColor},
        {normaldepth_edge, 0u},
        {object_edge,      0u},
      },
    });

    TPostFxPipeline<SceneFx>::init(context);
  }
};

/* -------------------------------------------------------------------------- */

class SampleApp final : public Application {
 public:
  SampleApp() = default;
  ~SampleApp() = default;

 private:
  bool setup() final {
    wm_->set_title("09 - una riga alla volta");

    setupCamera();

    /* Fx Pipeline. */
    toon_pipeline_.init(context_);
    toon_pipeline_.setup(renderer_.surface_size());

    return setupModel(ASSETS_DIR "models/DamagedHelmet.glb");
  }

  void release() final {
    toon_pipeline_.release();

    if (model_.valid()) {
      assets_.releaseAsset(model_);
      model_ = {};
    }
  }

  void update(float const /*dt*/) final {
    auto scene = toon_pipeline_.entry_fx();

    scene->setCamera(camera_);
    scene->setWorldMatrix(
      lina::rotation_matrix_axis(vec3(-0.25f, 1.0f, -0.15f), frame_time() * 0.075f)
    );
  }

  void draw(CommandEncoder const& cmd) final {
    /* Main rendering + Toon post-processing. */
    toon_pipeline_.execute(cmd);

    /* Blit the result directly to the current swapchain image. */
    renderer_.blitColor(cmd, toon_pipeline_.image_output());

    /* Draw UI on top. */
    drawUI(cmd);
  }

  void buildUI() final {
    ImGui::Begin("Settings");
    {
      ImGui::Text("FPS: %.1f", ImGui::GetIO().Framerate);
      ImGui::Separator();

      if (ImGui::CollapsingHeader("Post-Processing")) {
        toon_pipeline_.setupUI();
      }
    }
    ImGui::End();
  }

 private:
  void setupCamera() {
    camera_.makePerspective(
      lina::radians(45.0f),
      viewport_size_.width,
      viewport_size_.height,
      0.01f,
      500.0f
    );
    camera_.set_controller(&arcball_controller_);

    arcball_controller_.set_view(lina::kTwoPi/16.0f, lina::kTwoPi/8.0f, false);
    arcball_controller_.set_dolly(4.0f, false);
  }

  /* Load the model on device (not in the scene tree) and hand it to SceneFx. */
  bool setupModel(std::string_view filename) {
    model_ = assets_.loadAsset(filename);
    if (!model_.valid()) {
      LOGE("Asset \"{}\" failed to load.", filename);
      return false;
    }

    /* Prefab are kept host side by the AssetManager. */
    auto const* prefab = assets_.findPrefab(model_);
    if (!prefab || prefab->nodes.empty()) {
      LOGE("Asset \"{}\" has no root node.", filename);
      return false;
    }
    auto const root_local = prefab->nodes[0].transform.toLocalMatrix();

    auto scene = toon_pipeline_.entry_fx();
    scene->setAsset(renderer_.gpu_pool(), model_, root_local);
    scene->setProjectionMatrix(camera_.proj());

    return true;
  }

 private:
  ArcBallController arcball_controller_{};
  ToonFxPipeline toon_pipeline_{};
  AssetHandle model_{};
};

// ----------------------------------------------------------------------------

ENTRY_POINT(SampleApp)

/* -------------------------------------------------------------------------- */