/* -------------------------------------------------------------------------- */
//
//    05 - Hello Stencil Op
//
//  Where we look into the abyss via a multi passes stencil effect.
//
/* -------------------------------------------------------------------------- */

#include "aer/application.h"
#include "aer/core/enum_array.h"

#include "aer/core/geometry/geometry.h"
#include "aer/renderer/resources/mesh_utils.h"

namespace shader_interop {
#include "shaders/interop.h"
}

/* -------------------------------------------------------------------------- */

class SampleApp final : public Application {
 public:
  using HostData_t = shader_interop::UniformData;

  static constexpr float kPortalSize = 2.35f;

  /* Local Device geometry handler for the sample. */
  struct StaticMesh_t : public Geometry {
    backend::Buffer vertex;
    backend::Buffer index;

    void draw(RenderPassEncoder const& pass, uint32_t instance_count = 1u) const {
      pass.bindVertexBuffer(vertex);
      pass.bindIndexBuffer(index, ToVkIndexType(index_format()));
      pass.drawIndexed(index_count(), instance_count);
    }

    [[nodiscard]]
    VkPrimitiveTopology vk_primitive_topology() const {
      return ToVkPrimitiveTopology(topology());
    }
  };

  enum class PipelineID : uint32_t {
    StencilMask,
    StencilTest,
    DepthMask,
    Rendering,
    kCount
  };

 public:
  SampleApp() = default;
  ~SampleApp() {}

 private:
  bool setup() final {
    wm_->set_title("05 - přemýšlet s portály");

    renderer_.set_clear_color({ 0.01f, 0.01f, 0.01f, 1.0f });

    /* Initialize the scene data. */
    host_data_.scene.camera = {
      .viewMatrix = lina::lookat_matrix(
        vec3f(0.0f, 0.0f, 4.0f),
        vec3f(0.0f, 0.0f, 0.0f),
        vec3f(0.0f, 1.0f, 0.0f)
      ),
      .projectionMatrix = lina::perspective_matrix(
        lina::radians(60.0f),
        static_cast<float>(viewport_size_.width) / static_cast<float>(viewport_size_.height),
        0.01f,
        500.0f,
        lina::neg_z,
        lina::zero_to_one
      ),
    };

    /* Create Uniform, Vertices, and Indices Buffers. */
    {
      auto cmd = context_.createTransientCommandEncoder();

      uniform_buffer_ = cmd.createBufferAndUpload(
        &host_data_, sizeof(host_data_),
        VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT
      );

      // Plane
      {
        auto &mesh = plane_;
        Geometry::MakePlane(mesh, kPortalSize);

        mesh.vertex = cmd.createBufferAndUpload(
          mesh.vertices(),
          VK_BUFFER_USAGE_VERTEX_BUFFER_BIT
        );
        mesh.index = cmd.createBufferAndUpload(
          mesh.indices(),
          VK_BUFFER_USAGE_INDEX_BUFFER_BIT
        );
      }

      // Torus
      {
        auto &mesh = torus_;

        float const r = 0.5f * kPortalSize;
        Geometry::MakeTorus2(mesh, r, r * lina::kSqrtTwo, 48u, 32u);

        mesh.vertex = cmd.createBufferAndUpload(
          mesh.vertices(),
          VK_BUFFER_USAGE_VERTEX_BUFFER_BIT
        );
        mesh.index = cmd.createBufferAndUpload(
          mesh.indices(),
          VK_BUFFER_USAGE_INDEX_BUFFER_BIT
        );
      }

      context_.finishTransientCommandEncoder(cmd);

      // Clear host data once the command buffer has completed.
      plane_.clearIndicesAndVertices();
      torus_.clearIndicesAndVertices();
    }

    /* Descriptor set. */
    {
      descriptor_set_layout_ = context_.createDescriptorSetLayout({
        {
          .binding = shader_interop::kDescriptorSetBinding_UniformBuffer,
          .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
          .descriptorCount = 1u,
          .stageFlags = VK_SHADER_STAGE_VERTEX_BIT,
          .bindingFlags = VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT
                        | VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT
                        | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT
                        ,
        },
      });

      descriptor_set_ = context_.createDescriptorSet(descriptor_set_layout_, {
        {
          .binding = shader_interop::kDescriptorSetBinding_UniformBuffer,
          .type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
          .buffers = { { uniform_buffer_.buffer } }
        },
      });
    }

    /* Create a Pipeline Layout to be shared. */
    pipeline_layout_ = context_.createPipelineLayout({
      .setLayouts = { descriptor_set_layout_ },
      .pushConstantRanges = {
        {
          .stageFlags = VK_SHADER_STAGE_VERTEX_BIT,
          .size = sizeof(shader_interop::PushConstant),
        }
      },
    });

    auto shader = context_.createShaderModule(SAMPLE_SPIRV_DIR, "main.slang");


    /* Setup the pipelines. */
    {
      // Set the the attribute location manually,
      // we could also use the default renderer layout which is the same here.
      auto attrib_locations = Geometry::AttributeLocationMap({
        { Geometry::AttributeType::Position, shader_interop::kAttribLocation_Position },
        { Geometry::AttributeType::Texcoord, shader_interop::kAttribLocation_Texcoord },
        { Geometry::AttributeType::Normal,   shader_interop::kAttribLocation_Normal },
      });;
      auto plane_buffer_descs = CreatePipelineVertexBufferDescriptors(plane_, attrib_locations);
      auto torus_buffer_descs = CreatePipelineVertexBufferDescriptors(torus_, attrib_locations);

      /* Pipeline descriptor "shared" between the stencil and the depth mask pipelines. */
      auto mask_pipeline_descriptor = GraphicsPipelineDescriptor_t{
        .vertex = {
          .module = shader.handle,
          .entryPoint = "vertexMain",
          .buffers = plane_buffer_descs,
        },
        .fragment = {
          .module = shader.handle,
          .entryPoint = "fragmentMain",
          .targets = { {.writeMask = 0u} },
        },
        .depthStencil = {
          .depthTestEnable = VK_TRUE,
          .depthWriteEnable = VK_FALSE,
          .depthCompareOp = VK_COMPARE_OP_ALWAYS,
          .stencilTestEnable = VK_TRUE,
          .stencilFront = {
            .failOp = VK_STENCIL_OP_REPLACE,
            .passOp = VK_STENCIL_OP_REPLACE,
            .depthFailOp = VK_STENCIL_OP_REPLACE,
            .compareOp = VK_COMPARE_OP_ALWAYS,
            .compareMask = 0xFF,
            .writeMask = 0xFF,
            .reference = 1u,
          },
        },
        .primitive = {
          .topology = plane_.vk_primitive_topology(),
          .cullMode = VK_CULL_MODE_BACK_BIT,
        }
      };

      /* Render inside the stencil buffer. */
      pipelines_[PipelineID::StencilMask] = context_.createGraphicsPipeline(
        pipeline_layout_, mask_pipeline_descriptor
      );

      /* Render inside the portal using the stencil test and the instancing vertex shader. */
      pipelines_[PipelineID::StencilTest] = context_.createGraphicsPipeline(
        pipeline_layout_,
        {
          .vertex = {
            .module = shader.handle,
            .entryPoint = "vertexMain",
            .specializationConstants = {
              {
                shader_interop::kSpecializationConstant_TransformPosition,
                VK_TRUE
              },
            },
            .buffers = torus_buffer_descs,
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
            .depthWriteEnable = VK_TRUE,
            .depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL,
            .stencilTestEnable = VK_TRUE,
            .stencilFront = {
              .failOp = VK_STENCIL_OP_KEEP,
              .passOp = VK_STENCIL_OP_KEEP,
              .depthFailOp = VK_STENCIL_OP_KEEP,
              .compareOp = VK_COMPARE_OP_EQUAL,
              .compareMask = 0xFF,
              .writeMask = 0xFF,
              .reference = 1u,
            },
          },
          .primitive = {
            .topology = torus_.vk_primitive_topology(),
            .cullMode = VK_CULL_MODE_BACK_BIT,
          }
        }
      );

      /* Render in the depth buffer, to mask the portal once we've rendered into it. */
      mask_pipeline_descriptor.depthStencil.depthWriteEnable = VK_TRUE;
      pipelines_[PipelineID::DepthMask] = context_.createGraphicsPipeline(
        pipeline_layout_, mask_pipeline_descriptor
      );

      /* Regular rendering pipeline, used outside the portal. Does not use the stencil buffer. */
      pipelines_[PipelineID::Rendering] = context_.createGraphicsPipeline(
        pipeline_layout_,
        {
          .vertex = {
            .module = shader.handle,
            .entryPoint = "vertexMain",
            .buffers = torus_buffer_descs,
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
            .depthWriteEnable = VK_TRUE,
            .depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL,
          },
          .primitive = {
            .topology = torus_.vk_primitive_topology(),
            .cullMode = VK_CULL_MODE_BACK_BIT,
          }
        }
      );
    }

    context_.releaseShaderModule(shader);

    return true;
  }

  void release() final {
    for (auto const& pipeline : pipelines_) {
      context_.destroyPipeline(pipeline);
    }
    context_.destroyResources(
      descriptor_set_layout_,
      pipeline_layout_,
      plane_.index,
      plane_.vertex,
      torus_.index,
      torus_.vertex,
      uniform_buffer_
    );
  }

  void draw(CommandEncoder const& cmd) final {
    float const tick{ frame_time() };

    mat4 const portal_world_matrix = lina::mul(
      lina::rotation_matrix_x(lina::kHalfPi),
      lina::rotation_matrix_axis(
        vec3(2.45f * cosf(0.5f * tick), 1.35f, -1.4 * sinf(0.35f * tick)),
        0.35f * tick
      )
    );

    /* As the pipeline shared the same layout, we can bind them just once directly. */
    cmd.bindDescriptorSet(
      descriptor_set_, pipeline_layout_, VK_SHADER_STAGE_VERTEX_BIT
    );

    /* All objects but the last one use the same world matrix. */
    auto pc = push_constant_;
    pc.model.worldMatrix = portal_world_matrix;
    cmd.pushConstant(pc, pipeline_layout_, VK_SHADER_STAGE_VERTEX_BIT);

    auto pass = cmd.beginRendering();
    {
      pass.setViewportScissor(viewport_size_);

      // Draw the portal mask into the stencil buffer.
      pass.bindPipeline(pipelines_[PipelineID::StencilMask]);
      plane_.draw(pass);

      // Draw instanced rings when passing the stencil test.
      pass.bindPipeline(pipelines_[PipelineID::StencilTest]);
      torus_.draw(pass, 256u);

      // Draw the portal mask into the depth buffer.
      pass.bindPipeline(pipelines_[PipelineID::DepthMask]);
      plane_.draw(pass);

      // Draw regular objects 'outside' the portal.
      pass.bindPipeline(pipelines_[PipelineID::Rendering]);
      {
        // Portal frame.
        torus_.draw(pass);

        // Outer-ring.
        auto local_pc = pc;
        local_pc.model.worldMatrix = lina::mul(
          lina::scaling_matrix(vec3(3.0)),
          lina::rotation_matrix_z(-0.32f * tick)
        );
        pass.pushConstant(local_pc, VK_SHADER_STAGE_VERTEX_BIT);
        torus_.draw(pass);
      }
    }
    cmd.endRendering();
  }

 private:
  HostData_t host_data_{};
  backend::Buffer uniform_buffer_{};

  StaticMesh_t plane_{};
  StaticMesh_t torus_{};

  VkPipelineLayout pipeline_layout_{};
  VkDescriptorSetLayout descriptor_set_layout_{};
  VkDescriptorSet descriptor_set_{};
  shader_interop::PushConstant push_constant_{};

  EnumArray<Pipeline, PipelineID> pipelines_;
};

// ----------------------------------------------------------------------------

ENTRY_POINT(SampleApp)

/* -------------------------------------------------------------------------- */
