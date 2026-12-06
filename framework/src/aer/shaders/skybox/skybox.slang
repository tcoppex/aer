// ----------------------------------------------------------------------------
//
// Skybox : the box is drawn at max depth, and the cubemap is sampled with the
// box object coordinates.
//
// Entry points : skybox_vertex, skybox_fragment.
//
// ----------------------------------------------------------------------------

#include "skybox/interop.h"

import shared.tonemapping;

// ----------------------------------------------------------------------------

[[vk::binding(kDescriptorSetBinding_Skybox_Sampler, 0)]]
SamplerCube<float4> uCubemap;

[[vk::push_constant]]
ConstantBuffer<PushConstant> pushConstant;

// ----------------------------------------------------------------------------

struct VSInput {
  [[vk::location(0)]] float3 position : POSITION;
};

struct VSOutput {
  [[vk::location(0)]] float3 view : TEXCOORD0;
  float4 position : SV_Position;
};

[shader("vertex")]
VSOutput vertexMain(VSInput input, uint viewId : SV_ViewID) {
  const float4 clip_pos = mul(
    pushConstant.mvpMatrix[0], // GetModelViewProjMatrix(pushConstant, viewId),
    float4(input.position, 1.0)
  );

  VSOutput output;

  // Use the box object coordinates in [-1, 1] as texture coordinates.
  output.view = normalize(2.0 * input.position);

  // Assure depth value is always at 1.0.
  output.position = clip_pos.xyww;

  return output;
}

// ----------------------------------------------------------------------------

struct FSInput {
  [[vk::location(0)]] float3 view : TEXCOORD0;
};

[shader("fragment")]
float4 fragmentMain(FSInput input) : SV_Target0 {
  const float3 radiance = pushConstant.hdrIntensity
                        * uCubemap.SampleLevel(input.view, 0.0).rgb
                        ;

  const float3 color = tonemapping::to_linear(
    radiance,
    pushConstant.exposure,
    (tonemapping::Mode)int(pushConstant.tonemapping)
  );

  return float4(color, 1.0);
}

// ----------------------------------------------------------------------------
