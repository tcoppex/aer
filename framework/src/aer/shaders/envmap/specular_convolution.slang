// ----------------------------------------------------------------------------
//
// Calculate the specular prefiltered convolution of an environment map.
//
// Increasing level of the cubemap correspond to a higher rough reflection level.
//
// Ref for optimizations :
//  * https://placeholderart.wordpress.com/2015/07/28/implementation-notes-runtime-environment-map-filtering-for-image-based-lighting/
//  * https://developer.nvidia.com/gpugems/gpugems3/part-iii-rendering/chapter-20-gpu-based-importance-sampling
//  * https://www.tobias-franke.eu/log/2014/03/30/notes_on_importance_sampling.html
//
// ----------------------------------------------------------------------------

#include "envmap/interop.h"

import shared.maths;

// ----------------------------------------------------------------------------

[[vk::binding(kDescriptorSetBinding_Sampler, 0)]]
SamplerCube<float4> inDiffuseEnvmap;

// One cube view per mip level (indexed with the push constant mip level).
[[vk::binding(kDescriptorSetBinding_StorageImageArray, 0)]]
[[vk::image_format("rgba16f")]]
RWTexture2DArray<float4> outSpecularEnvmap[];

[[vk::push_constant]]
ConstantBuffer<PushConstant> pushConstant;

// ----------------------------------------------------------------------------

[shader("compute")]
[numthreads(kCompute_Specular_kernelSize_x, kCompute_Specular_kernelSize_y, 1)]
void specular_convolution(uint3 tid : SV_DispatchThreadID) {
  const int3 coords = int3(tid);
  const int resolution = int(pushConstant.mapResolution);

  if (!all(coords < int3(resolution, resolution, 6))) {
    return;
  }

  // --------------

  const int numSamples = int(pushConstant.numSamples);
  const float inv_samples = 1.0 / float(numSamples);
  const uint mip_level = pushConstant.mipLevel;

  const float roughness_sqr = pushConstant.roughnessSquared;
  const float roughness = sqrt(roughness_sqr);

  // When calculating the envmap, the Reflection ray is the View direction & the Normal.
  const float3 N = maths::cubemap_view_direction(coords, resolution);
  const float3 V = N;

  // World-space basis from the view direction / normal.
  const float3x3 basis_ws = maths::basis_from_view(V);

  float3 prefilteredColor = float3(0.0);
  float totalWeight = 0.0;

  for (int i = 0; i < numSamples; ++i) {
    const float2 pt = maths::hammersley2d(i, inv_samples);
#if 0
    const float3 H = maths::importance_sample_ggx(basis_ws, pt, roughness);
#else
    const float3 H = maths::fast_importance_sample_ggx(basis_ws, pt, roughness_sqr);
#endif
    const float v_dot_h = dot(V, H);
    const float3 L = normalize(2.0 * v_dot_h * H - V);
    const float n_dot_l = max(dot(N, L), 0.0);

    if (n_dot_l > 0.0) {
      // Split sum approximation (Karis 2013) : the samples are already
      // distributed according to the GGX lobe, they only need to be weighted
      // by N.L (weighting by 1/pdf would cancel the importance sampling).
      prefilteredColor += inDiffuseEnvmap.SampleLevel(L, 0.0).rgb * n_dot_l;
      totalWeight += n_dot_l;
    }
  }
  prefilteredColor /= max(totalWeight, 0.0001);

  // --------------

  outSpecularEnvmap[NonUniformResourceIndex(mip_level)][uint3(coords)] = float4(prefilteredColor, 1.0);
}

// ----------------------------------------------------------------------------
