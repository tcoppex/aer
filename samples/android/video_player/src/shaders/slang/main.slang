#include "../interop.h"

import shared.tonemapping;

// ----------------------------------------------------------------------------

[[vk::binding(1, 0)]]
Sampler2D videoTexture;

[[vk::push_constant]]
PushConstant pushConstant;

struct VSOutput
{
  float4 position : SV_Position;
  float2 uv : TEXCOORD0;
};

// ----------------------------------------------------------------------------
// Vertex Shader
// ----------------------------------------------------------------------------

[shader("vertex")]
VSOutput vertexMain(
  uint vertexID : SV_VertexID
)
{
  float2 positions[3] = {
    float2(-1.0, -1.0),
    float2( 3.0, -1.0),
    float2(-1.0,  3.0)
  };

  float2 uvs[3] = {
    float2(0.0, 1.0),
    float2(2.0, 1.0),
    float2(0.0, -1.0)
  };

  VSOutput output;
  output.position = float4(positions[vertexID], 0.0, 1.0);
  output.uv = uvs[vertexID] * pushConstant.uvTransform.xy + pushConstant.uvTransform.zw;

  return output;
}

// ----------------------------------------------------------------------------
// Fragment Shader
// ----------------------------------------------------------------------------

float3 srgbToLinear(float3 c)
{
  return tonemapping::to_linear(c, 1.0, tonemapping::Mode.Linear);
}

[shader("fragment")]
float4 fragmentMain(VSOutput input) : SV_Target0
{
  let rgb = videoTexture.Sample(input.uv).rgb;
  return float4(srgbToLinear(rgb), 1.0);
}
