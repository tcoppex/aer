#ifndef AER_ASSETS_TYPES_MATERIAL_H_
#define AER_ASSETS_TYPES_MATERIAL_H_

#include "aer/core/common.h"

namespace assets {

/* -------------------------------------------------------------------------- */

/* Lazy host-side material proxy to be translated by the renderer. */
struct MaterialProxy {
  struct TextureBinding {
    uint32_t basecolor{kInvalidIndexU32};
    uint32_t normal{kInvalidIndexU32};
    uint32_t occlusion{kInvalidIndexU32};
    uint32_t emissive{kInvalidIndexU32};
    uint32_t roughness_metallic{kInvalidIndexU32};
  } bindings{};

  vec3 emissive_factor{};
  float alpha_cutoff{0.5f};
  bool double_sided{};

  struct {
    vec4 basecolor_factor{};
    float metallic_factor{};
    float roughness_factor{};
  } pbr_mr;
};

/* -------------------------------------------------------------------------- */

} // namespace "assets"

#endif // AER_ASSETS_TYPES_MATERIAL_H_
