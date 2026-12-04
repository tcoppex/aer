// ----------------------------------------------------------------------------
//
// Create a cubemap texture from a spherical image.
//
// The shader expects a grid of the resolution of the cubemap in XY, and the
// number of faces (6) on Z.
//
// Refs: http://paulbourke.net/panorama/cubemaps/
//
// ----------------------------------------------------------------------------

#include "envmap/interop.h"

import shared.maths;

// ----------------------------------------------------------------------------

[[vk::binding(kDescriptorSetBinding_Sampler, 0)]]
Sampler2D<float4> uSphericalTex;

[[vk::binding(kDescriptorSetBinding_StorageImage, 0)]]
[[vk::image_format("rgba16f")]]
RWTexture2DArray<float4> CubeMap;

[[vk::push_constant]]
ConstantBuffer<PushConstant> pushConstant;

// ----------------------------------------------------------------------------

[shader("compute")]
[numthreads(kCompute_SphericalTransform_kernelSize_x, kCompute_SphericalTransform_kernelSize_y, 1)]
void spherical_to_cubemap(uint3 tid : SV_DispatchThreadID) {
  const int3 coords = int3(tid);
  const int resolution = int(pushConstant.mapResolution);

  if (!all(coords < int3(resolution, resolution, 6))) {
    return;
  }

  const float3 view = maths::cubemap_view_direction(coords, resolution);
  const float2 spherical_coords = maths::cubemap_to_spherical_coords(view);
  const float4 data = uSphericalTex.SampleLevel(spherical_coords, 0.0);

  CubeMap[uint3(coords)] = data;
}

// ----------------------------------------------------------------------------
