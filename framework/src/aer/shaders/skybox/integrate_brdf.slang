// ----------------------------------------------------------------------------
//
// Calculate the 2D look-up table for the environment BRDF.
//  X is the cosine of the view angle, ie. N dot V.
//  Y is the roughness of the material.
//
// This could be further improved by dividing samples by threads (in grid Z).
//
// Reference :
//  * "Real Shading in Unreal Engine 4" - Brian Karis
//
// ----------------------------------------------------------------------------

#include "skybox/interop.h"

import shared.maths;            // for importance_sample_ggx
import shared.lighting.pbr;     // for gf_smith_ggx

// ----------------------------------------------------------------------------

[[vk::binding(kDescriptorSetBinding_IntegrateBRDF_StorageImage, 0)]]
[[vk::image_format("rg16f")]]
RWTexture2D<float2> outImage[];

[[vk::push_constant]]
ConstantBuffer<PushConstant> pushConstant;

// ----------------------------------------------------------------------------

float2 integrate_brdf(float n_dot_v, float roughness, int numSamples) {
  float2 brdf = float2(0.0);

  const float inv_samples   = 1.0 / float(numSamples);
  const float roughness_sqr = pow(roughness, 2.0);
  const float3x3 basis_ws   = maths::basis_from_view(float3(0.0, 0.0, 1.0));

  const float3 V = float3(sqrt(1.0 - pow(n_dot_v, 2.0)), 0.0, n_dot_v);

  for (int i = 0; i < numSamples; ++i) {
    const float2 pt = maths::hammersley2d(i, inv_samples);

#if 0
    const float3 H = maths::importance_sample_ggx(basis_ws, pt, roughness);
#else
    const float3 H = maths::fast_importance_sample_ggx(basis_ws, pt, roughness_sqr);
#endif

    float v_dot_h = dot(V, H);
    const float3 L = /*normalize*/(2.0 * v_dot_h * H - V);

    const float n_dot_l = saturate(L.z);

    if (n_dot_l > 0.0) {
      const float n_dot_h = saturate(H.z);
      v_dot_h = saturate(v_dot_h);

      const float G     = pbr::gf_SmithGGX(n_dot_v, n_dot_l, roughness_sqr);
      const float G_Vis = G * v_dot_h / (n_dot_h * n_dot_v);
      const float Fc    = pow(1.0 - v_dot_h, 5.0);

      brdf += float2(1.0 - Fc, Fc) * G_Vis;
    }
  }
  brdf *= inv_samples;

  return brdf;
}

// ----------------------------------------------------------------------------

[shader("compute")]
[numthreads(kCompute_IntegrateBRDF_kernelSize_x, kCompute_IntegrateBRDF_kernelSize_y, 1)]
void main(uint3 tid : SV_DispatchThreadID) {
  const int2 coords = int2(tid.xy);

  const int resolution = int(pushConstant.mapResolution);
  const int numSamples = int(pushConstant.numSamples);

  if (!all(coords < int2(resolution))) {
    return;
  }

  // Sample at texel centers : (n_dot_v = 0) would divide by zero in the integral,
  // and the lookup is done with a bilinear sampler.
  const float2 uv = (float2(coords) + 0.5) / float(resolution);
  const float2 data = integrate_brdf(uv.x, uv.y, numSamples);

  // (rg16f image : only the first two channels are stored)
  outImage[0][uint2(coords)] = data;
}

// ----------------------------------------------------------------------------
