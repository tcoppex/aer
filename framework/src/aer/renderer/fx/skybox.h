#ifndef AER_RENDERER_FX_SKYBOX_H_
#define AER_RENDERER_FX_SKYBOX_H_

#include "aer/core/common.h"

#include "aer/core/geometry/geometry.h"
#include "aer/renderer/pipeline.h"
#include "aer/renderer/fx/envmap.h"

namespace shader_interop::skybox {
#include "aer/shaders/skybox/interop.h" //
}

class Context;
class RenderContext;
class Camera;
class RenderPassCommander;

/* -------------------------------------------------------------------------- */

class Skybox {
 public:
  static constexpr uint32_t kBRDFLutResolution{ 512u };

 public:
  Skybox() = default;

  void init(RenderContext& context); //

  void release();

  bool setup(std::string_view hdr_filename); //

  void update(Camera const& camera);

  void render(RenderPassEncoder const& pass) const;

  Envmap const& envmap() const {
    return envmap_;
  }

  backend::Image const& specular_brdf_lut() const {
    return specular_brdf_lut_;
  }

  VkSampler const& sampler() const {
    return sampler_LinearClampMipMap_;
  }

  backend::Image const& prefiltered_specular_map() const {
    return envmap_.image(Envmap::ImageType::Specular);
  }

  backend::Image const& irradiance_map() const {
    return envmap_.image(Envmap::ImageType::Irradiance);
  }

  bool is_valid() const {
    return setuped_;
  }

  /* Brightness scale of the visible background only (lighting is unaffected). */
  void set_hdr_intensity(float intensity) {
    push_constant_.hdrIntensity = intensity;
  }

  float hdr_intensity() const {
    return push_constant_.hdrIntensity;
  }

  /* Display transform of the background : linear exposure scale (2^EV) and
   * tonemapping operator (Tonemapping value, cf. renderer_flags.h). */
  void set_display(float exposure, uint32_t tonemapping) {
    push_constant_.exposure = exposure;
    push_constant_.tonemapping = tonemapping;
  }

 private:
  void computeSpecularBRDFLookup();

 private:
  using PushConstant_t = shader_interop::skybox::PushConstant;

  RenderContext const* context_ptr_{};

  Envmap envmap_{};

  backend::Image specular_brdf_lut_{};
  VkSampler sampler_LinearClampMipMap_{};

  Geometry cube_{};
  backend::Buffer vertex_buffer_{};
  backend::Buffer index_buffer_{};

  VkDescriptorSetLayout descriptor_set_layout_{};
  VkDescriptorSet descriptor_set_{};

  VkPipelineLayout pipeline_layout_{};
  Pipeline graphics_pipeline_{};

  PushConstant_t push_constant_{
    .hdrIntensity = 1.0f,
    .exposure = 1.0f,
  };

  bool setuped_{};
};

/* -------------------------------------------------------------------------- */

#endif // AER_RENDERER_FX_SKYBOX_H_
