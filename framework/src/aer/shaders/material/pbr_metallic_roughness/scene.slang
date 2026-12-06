#include <material/pbr_metallic_roughness/interop.h>
#include <material/renderer_flags.h>

import shared.lighting.lighting;
import shared.lighting.pbr;
import shared.tonemapping;
import shared.dither;

/* -------------------------------------------------------------------------- */

[[vk::constant_id(0)]]
const bool kUseAlphaCutoff = false;

[[vk::push_constant]]
PushConstant pushConstant;

[[vk::binding(kDescriptorSet_Scene_IBL_Prefiltered,  kDescriptorSet_Scene)]]
SamplerCube uEnvMapPrefiltered;

[[vk::binding(kDescriptorSet_Scene_IBL_Irradiance,   kDescriptorSet_Scene)]]
SamplerCube uEnvMapIrradiance;

[[vk::binding(kDescriptorSet_Scene_IBL_SpecularBRDF, kDescriptorSet_Scene)]]
Sampler2D uSpecularBRDF;

[[vk::binding(kDescriptorSet_Scene_Textures,         kDescriptorSet_Scene)]]
Sampler2D uTextureChannels[];

// ----------------------------------------------------------------------------

FrameData* GetFrameData() {
  return (FrameData*)pushConstant.generic.frame_buffer_address;
}

TransformData GetTransform() {
  let transforms = (TransformData*)pushConstant.generic.transform_buffer_address;
  return transforms[pushConstant.generic.transform_index];
}

Material GetMaterial() {
  let materials = (Material*)pushConstant.generic.material_buffer_address;
  return materials[pushConstant.generic.material_index];
}

// ----------------------------------------------------------------------------

struct VSInput {
  [[vk::location(kAttribLocation_Position)]] float3 position : POSITION;
  [[vk::location(kAttribLocation_Normal)]]   float3 normal   : NORMAL;
  [[vk::location(kAttribLocation_Texcoord)]] float2 texcoord : TEXCOORD0;
  [[vk::location(kAttribLocation_Tangent)]]  float4 tangent  : TANGENT;
};

struct VSOutput {
  float4 clipPosition : SV_Position;
  float3 positionWS;
  float3 normalWS;
  float4 tangentWS;
  float2 texcoord;
};

// ----------------------------------------------------------------------------

[shader("vertex")]
VSOutput vertexMain(VSInput input, uint viewIndex : SV_ViewID) {
  let frame     = GetFrameData();
  let transform = GetTransform();
  let camera    = frame->cameras[viewIndex];

  let worldMatrix  = mul(frame->default_world_matrix, transform.worldMatrix);
  let normalMatrix = (float3x3)worldMatrix;
  let worldPos     = mul(worldMatrix, float4(input.position, 1.0));

  VSOutput output;
  output.clipPosition = mul(camera.viewProjMatrix, worldPos);
  output.positionWS   = worldPos.xyz;
  output.normalWS     = normalize(mul(normalMatrix, input.normal));
  output.tangentWS    = float4(normalize(mul(normalMatrix, input.tangent.xyz)), input.tangent.w);
  output.texcoord     = input.texcoord;
  return output;
}

// ----------------------------------------------------------------------------

float3 CalculateWorldNormal(
  float3 normalWS,
  float4 tangentWS,
  float3 normalTS,
  float3 posWS,
  float2 uv
) {
  // Screen-space derivatives [must stay out of any branch].
  let dp1  = ddx(posWS);
  let dp2  = ddy(posWS);
  let duv1 = ddx(uv);
  let duv2 = ddy(uv);

  let N = normalize(normalWS);
  float3 T = tangentWS.xyz;
  float  w = tangentWS.w;

  if (dot(T, T) > 1e-10) {
    T = normalize(T);
  } else {
    // (when no tangents available we derive the frame from the uv gradients)
    let det = duv1.x * duv2.y - duv2.x * duv1.y;
    if (abs(det) < 1e-12) {
      return N;
    }
    T = (duv2.y * dp1 - duv1.y * dp2) / det;
    T = T - N * dot(N, T);
    if (dot(T, T) < 1e-20) {
      return N;
    }
    T = normalize(T);
    w = 1.0;
  }

  let B = cross(N, T) * w;
  return normalize(T * normalTS.x
                 + B * normalTS.y
                 + N * normalTS.z);
}

float calculate_near_visibility(FrameData* frame, float3 posWS) {
  let lo = frame->near_fade_min;
  let hi = frame->near_fade_max;
  if (hi <= 0.0) {
    return 1.0;
  }
  let d = distance(posWS, frame->cameraPos_Time.xyz);
  return saturate((d - lo) / max(hi - lo, 1e-4));
}

float CalculateVisibility(FrameData *frame, float3 posWS) {
  return (1.0 - saturate(pushConstant.generic.dissolve))
       * calculate_near_visibility(frame, posWS);
}

// ----------------------------------------------------------------------------

lighting::FragInfo GetFragInfo(
  float3 eyeWS,
  float3 posWS,
  float3 normalWS,
  float2 uv
) {
  lighting::FragInfo f;
  f.P       = posWS;
  f.N       = normalWS;
  f.V       = normalize(eyeWS - posWS);
  f.R       = reflect(-f.V, f.N);
  f.uv      = uv;
  f.n_dot_v = saturate(dot(f.N, f.V));
  return f;
}

pbr::Surface CalculateSurface(
  FrameData* frame,
  lighting::FragInfo frag,
  Material mat,
  float3 mainColor
) {
  pbr::Surface s;

  s.color = mainColor;

  // Emissive.
  let emissive_base = GetTexture(mat.emissive_texture_id).Sample(frag.uv);
  s.emissive = lerp(float3(1.0), emissive_base.xyz, emissive_base.a) * mat.emissive_factor;

  // Roughness (G) + Metallic (B).
  let orm = GetTexture(mat.orm_texture_id).Sample(frag.uv);
  s.roughness = mat.roughness_factor * max(orm.y, 1e-3);
  s.metallic  = mat.metallic_factor * orm.z;

  // Ambient occlusion.
  s.ao = pow(GetTexture(mat.occlusion_texture_id).Sample(frag.uv).x, 1.5);

  // Image based lighting.
  s.irradiance = float3(1.0);
  if ((frame->renderer_states & (uint)RendererFlags::EnableIrradiance) != 0u) {
    s.irradiance = uEnvMapIrradiance.Sample(frag.N).rgb;
  }

  // (level i was baked for roughness = i / (levelCount - 1), cf. Envmap::computeSpecular)
  uint w, h, levels;
  uEnvMapPrefiltered.GetDimensions(0, w, h, levels);
  s.prefiltered = uEnvMapPrefiltered.SampleLevel(frag.R, s.roughness * float(levels - 1u)).rgb;

  s.BRDF = saturate(uSpecularBRDF.Sample(float2(frag.n_dot_v, s.roughness)).xy);

  return s;
}

// ----------------------------------------------------------------------------

[shader("fragment")]
float4 fragmentMain(VSOutput input) : SV_Target0 {
  let frame = GetFrameData();
  let mat   = GetMaterial();

  // Diffuse.
  let mainColor = GetTexture(mat.diffuse_texture_id).Sample(input.texcoord)
                * mat.diffuse_factor;

  // Early Alpha-Test.
  if (kUseAlphaCutoff && (mainColor.a <= mat.alpha_cutoff)) {
    discard;
  }

  // Screen-door fade (instance dissolve + geometry too close to the camera).
  {
    let visibility = CalculateVisibility(frame, input.positionWS);
    if (visibility < 1.0 && dither::screen_door_discard(visibility, input.clipPosition.xy)) {
      discard;
    }
  }

  // Detailed normal.
  let normalTS = normalize(GetTexture(mat.normal_texture_id).Sample(input.texcoord).rgb * 2.0 - 1.0);
  let normalWS = CalculateWorldNormal(
    input.normalWS, input.tangentWS, normalTS, input.positionWS, input.texcoord
  );

  let frag    = GetFragInfo(frame->cameraPos_Time.xyz, input.positionWS, normalWS, input.texcoord);
  let surface = CalculateSurface(frame, frag, mat, mainColor.rgb);

  let lighting_data = (LightingData*)frame->lighting_address;
  var color = pbr::shade(lighting::BruteForceGrid(lighting_data), frag, surface);

  color = tonemapping::to_linear(
    color, frame->exposure, tonemapping::Mode(frame->tonemapping)
  );

  return float4(color, mainColor.a);
}

/* -------------------------------------------------------------------------- */