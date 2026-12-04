// ----------------------------------------------------------------------------
//
// Irradiance of an environment map, using 2nd order spherical harmonics.
//
// cf. Ravi Ramamoorthi & Pat Hanrahan's technique as described in their 2001 paper
//    "An Efficient Representation for Irradiance Environment Maps"
//
// Pipeline (one entry point per pass, compile each with -entry <name>):
//
//   1. irradiance_calculate_coeff  : per-texel SH projection of the envmap
//   2. irradiance_reduce_step      : parallel sum of the partial SH (repeat until 1 element)
//   3. irradiance_transfer_coeff   : SH coefficients -> 3 irradiance matrices
//   4. irradiance_convolution      : evaluate the matrices into an irradiance cubemap
//
// ----------------------------------------------------------------------------

#include "envmap/interop.h"

import shared.maths;

// ----------------------------------------------------------------------------

[[vk::binding(kDescriptorSetBinding_Sampler, 0)]]
SamplerCube<float4> inEnvmap;

[[vk::binding(kDescriptorSetBinding_StorageImage, 0)]]
[[vk::image_format("rgba16f")]]
RWTexture2DArray<float4> outIrradianceEnvmap;

[[vk::binding(kDescriptorSetBinding_IrradianceSHCoeff_StorageBuffer, 0)]]
RWStructuredBuffer<SHCoeff> shCoeffs;

[[vk::binding(kDescriptorSetBinding_IrradianceSHMatrices_StorageBuffer, 0)]]
RWStructuredBuffer<SHMatrices> shMatrices; // single element

[[vk::push_constant]]
ConstantBuffer<PushConstant> pushConstant;

// ----------------------------------------------------------------------------
// 1. SH coefficients
// ----------------------------------------------------------------------------

float area(float x, float y) {
  return atan2(x * y, sqrt(x * x + y * y + 1.0));
}

float calculate_solid_angle(float u, float v, float texelSize) {
  const float x0 = u - texelSize;
  const float y0 = v - texelSize;
  const float x1 = u + texelSize;
  const float y1 = v + texelSize;
  return (area(x0, y0) + area(x1, y1))
       - (area(x0, y1) + area(x1, y0));
}

[shader("compute")]
[numthreads(kCompute_IrradianceSHCoeff_kernelSize_x, kCompute_IrradianceSHCoeff_kernelSize_y, 1)]
void irradiance_calculate_coeff(uint3 tid : SV_DispatchThreadID) {
  const int3 coords = int3(tid);
  const int resolution = int(pushConstant.mapResolution);

  if (!all(coords < int3(resolution, resolution, 1))) {
    return;
  }

  // Row pitch of the dispatched grid (gridDim.x * blockDim.x in the GLSL version,
  // i.e. the resolution rounded up to the workgroup size).
  const int kx = int(kCompute_IrradianceSHCoeff_kernelSize_x);
  const int pitch = ((resolution + kx - 1) / kx) * kx;
  const int gid = coords.x + coords.y * pitch;

  // --------------

  const float texelSize = 1.0 / float(resolution);
  const float u = (float(coords.x) + 0.5) * texelSize;
  const float v = (float(coords.y) + 0.5) * texelSize;

  // The solid angle is defined on the cube face in [-1, 1]^2, where a texel
  // is centered on (2u-1, 2v-1) and has an half extent of 1/resolution.
  const float solidAngle = calculate_solid_angle(2.0 * u - 1.0, 2.0 * v - 1.0, texelSize);

  SHCoeff shc;
  for (int i = 0; i < 9; ++i) {
    shc.data[i] = float4(0.0);
  }

  for (int faceId = 0; faceId < 6; ++faceId) {
    const float3 n = maths::cubemap_view_direction(u, v, faceId);
    const float3 radiance = inEnvmap.SampleLevel(n, 0.0).rgb;
    const float3 lambda = radiance * solidAngle;

    shc.data[0].xyz += lambda * 0.282095;
    shc.data[1].xyz += lambda * 0.488603 * n.y;
    shc.data[2].xyz += lambda * 0.488603 * n.z;
    shc.data[3].xyz += lambda * 0.488603 * n.x;
    shc.data[4].xyz += lambda * 1.092548 * n.x * n.y;
    shc.data[5].xyz += lambda * 1.092548 * n.y * n.z;
    shc.data[6].xyz += lambda * 0.315392 * (3.0 * n.z * n.z - 1.0);
    shc.data[7].xyz += lambda * 1.092548 * n.x * n.z;
    shc.data[8].xyz += lambda * 0.546274 * (n.x * n.x - n.y * n.y);

    shc.data[0].w += solidAngle;
  }

  // --------------

  shCoeffs[gid] = shc;
}

// ----------------------------------------------------------------------------
// 2. Reduction
// ----------------------------------------------------------------------------

groupshared float4 sharedData[kCompute_IrradianceReduceSHCoeff_kernelSize_x];

[shader("compute")]
[numthreads(kCompute_IrradianceReduceSHCoeff_kernelSize_x, 1, 1)]
void irradiance_reduce_step(
  uint3 gtid : SV_GroupThreadID,
  uint3 tid  : SV_DispatchThreadID,
  uint3 gid  : SV_GroupID
) {
  const uint localId   = gtid.x;
  const uint globalId  = tid.x;
  const uint groupSize = kCompute_IrradianceReduceSHCoeff_kernelSize_x;
  const uint groupId   = gid.x;

  // Out of range invocations must still reach the barriers, and contribute 0
  // (shared memory is not zero-initialized).
  SHCoeff local_sh;
  if (globalId < pushConstant.numElements) {
    local_sh = shCoeffs[pushConstant.readOffset + globalId];
  } else {
    for (int cid = 0; cid < 9; ++cid) {
      local_sh.data[cid] = float4(0.0);
    }
  }

  for (int cid = 0; cid < 9; ++cid) {
    sharedData[localId] = local_sh.data[cid];
    GroupMemoryBarrierWithGroupSync();

    for (uint offset = groupSize / 2; offset > 0; offset >>= 1) {
      if (localId < offset) {
        sharedData[localId] += sharedData[localId + offset];
      }
      GroupMemoryBarrierWithGroupSync();
    }

    if (localId == 0) {
      local_sh.data[cid] = sharedData[0];
    }
    // sharedData[0] must be read by thread 0 before the next iteration overwrites it.
    GroupMemoryBarrierWithGroupSync();
  }

  if (localId == 0) {
    shCoeffs[pushConstant.writeOffset + groupId] = local_sh;
  }
}

// ----------------------------------------------------------------------------
// 3. SH coefficients -> irradiance matrices
// ----------------------------------------------------------------------------

[shader("compute")]
[numthreads(1, 1, 1)]
void irradiance_transfer_coeff() {
  /* The last writeOffset is the current read offset. */
  SHCoeff shc = shCoeffs[pushConstant.writeOffset];

  const float total_weight = 4.0 / shc.data[0].w;

  for (int i = 0; i < 9; ++i) {
    shc.data[i] *= total_weight;
  }

  const float c1 = 0.429043;
  const float c2 = 0.511664;
  const float c3 = 0.743125;
  const float c4 = 0.886227;
  const float c5 = 0.247708;

  // Symmetric matrices : rows == columns, no layout concern.
  [unroll]
  for (int i = 0; i < 3; ++i) {
    shMatrices[0].data[i] = float4x4(
      float4(
        c1 * shc.data[8][i],
        c1 * shc.data[4][i],
        c1 * shc.data[7][i],
        c2 * shc.data[3][i]
      ),

      float4(
        c1 * shc.data[4][i],
       -c1 * shc.data[8][i],
        c1 * shc.data[5][i],
        c2 * shc.data[1][i]
      ),

      float4(
        c1 * shc.data[7][i],
        c1 * shc.data[5][i],
        c3 * shc.data[6][i],
        c2 * shc.data[2][i]
      ),

      float4(
        c2 * shc.data[3][i],
        c2 * shc.data[1][i],
        c2 * shc.data[2][i],
        c4 * shc.data[0][i] - c5 * shc.data[6][i]
      )
    );
  }
}

// ----------------------------------------------------------------------------
// 4. Irradiance convolution
// ----------------------------------------------------------------------------

[shader("compute")]
[numthreads(kCompute_Irradiance_kernelSize_x, kCompute_Irradiance_kernelSize_y, 1)]
void irradiance_convolution(uint3 tid : SV_DispatchThreadID) {
  const int3 coords = int3(tid);
  const int resolution = int(pushConstant.mapResolution);

  if (!all(coords < int3(resolution, resolution, 6))) {
    return;
  }

  // --------------

  const float4 n = float4(maths::cubemap_view_direction(coords, resolution), 1.0);

  // (the 2nd order SH approximation can ring below zero near strong lights)
  const float3 irradiance = max(float3(
    dot(n, mul(shMatrices[0].data[0], n)),
    dot(n, mul(shMatrices[0].data[1], n)),
    dot(n, mul(shMatrices[0].data[2], n))
  ), float3(0.0));

  // --------------

  outIrradianceEnvmap[uint3(coords)] = float4(irradiance, 1.0);
}

// ----------------------------------------------------------------------------
