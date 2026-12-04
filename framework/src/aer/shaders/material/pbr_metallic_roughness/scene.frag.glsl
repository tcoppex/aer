#version 460

#extension GL_GOOGLE_include_directive : require

// ----------------------------------------------------------------------------

#include <shared/maths.glsl>
#include <shared/dither.glsl>
#include <shared/lighting/pbr.glsl>
#include <shared/tonemapping.glsl>

#include <material/pbr_metallic_roughness/interop.h>
#include <material/renderer_flags.h>

// ----------------------------------------------------------------------------

layout(constant_id = 0) const bool constant_kUseAlphaCutoff = false;

layout(buffer_reference, scalar)
readonly buffer FrameBufferRef {
  FrameData uFrameData;
};

layout(buffer_reference, scalar)
readonly buffer MaterialBufferRef {
  Material materials[];
};

layout(set = kDescriptorSet_Scene, binding = kDescriptorSet_Scene_IBL_Prefiltered)
uniform samplerCube uEnvMapPrefilterd;

layout(set = kDescriptorSet_Scene, binding = kDescriptorSet_Scene_IBL_Irradiance)
uniform samplerCube uEnvMapIrradiance;

layout(set = kDescriptorSet_Scene, binding = kDescriptorSet_Scene_IBL_SpecularBRDF)
uniform sampler2D uSpecularBRDF;

layout(set = kDescriptorSet_Scene, binding = kDescriptorSet_Scene_Textures)
uniform sampler2D[] uTextureChannels;

layout(push_constant, scalar) uniform PushConstant_ {
  PushConstant pushConstant;
};

// ----------------------------------------------------------------------------

layout(location = 0) in vec3 vPositionWS;
layout(location = 1) in vec3 vNormalWS;
layout(location = 2) in vec4 vTangentWS;
layout(location = 3) in vec2 vTexcoord;

layout(location = 0) out vec4 fragColor;

// ----------------------------------------------------------------------------

vec4 sample_DiffuseColor(in Material mat) {
  return texture(GetTexture(mat.diffuse_texture_id), vTexcoord).rgba;
}

vec3 sample_NormalMap(in Material mat) {
  vec3 normal = texture(GetTexture(mat.normal_texture_id), vTexcoord).rgb;
  return normalize(normal * 2.0 - 1.0);
}

// ----------------------------------------------------------------------------

vec3 calculate_world_space_normal(in vec3 normalWS, in vec4 tangentWS, in vec3 normalTS) {
#if 1
  vec3 normal = normalize(normalWS);

  // TBN basis to transform from tangent-space to world-space.
  // We do not have to normalize this interpolated vectors to get the TBN.
  vec3 tangent = normalize(tangentWS.xyz);
       tangent = clamp(tangent, vec3(-1), vec3(1)); //

  const vec3 bitangent = cross(normal, tangent) * tangentWS.w;
  const mat3 TBN = mat3(tangent, bitangent, normal);

  // World-space bump normal.
  return normalize(TBN * normalTS);
#else
  return vNormalWS;
#endif
}

float calculate_near_visibility(in FrameData frameData, in vec3 posWS) {
  const float lo = frameData.near_fade_min;
  const float hi = frameData.near_fade_max;
  if (hi <= 0.0) {
    return 1.0;
  }
  const float d = distance(posWS, frameData.cameraPos_Time.xyz);
  return saturate((d - lo) / max(hi - lo, 1e-4));
}

float calculate_visibility(in FrameData frameData, in vec3 posWS) {
  float visibility = 1.0 - saturate(pushConstant.generic.dissolve);
  visibility *= calculate_near_visibility(frameData, posWS);
  return visibility;
}

FragInfo_t calculate_world_space_frag_info(
  in vec3 eyeWS,
  in vec3 posWS,
  in vec3 normalWS,
  in vec2 texCoord
) {
  FragInfo_t frag;

  frag.P        = posWS;
  frag.N        = normalWS;
  frag.V        = normalize(eyeWS - frag.P);
  frag.R        = reflect(-frag.V, frag.N);
  frag.uv       = texCoord;
  frag.n_dot_v  = dot(frag.N, frag.V);

  // Deal with double sided plane.
  // frag.N *= sign(frag.n_dot_v);

  frag.n_dot_v = saturate(frag.n_dot_v);

  return frag;
}

bool has_render_state(uint state_bits) {
  return (GetFrameData().renderer_states & state_bits) == state_bits;
}

PBRMetallicRoughness_Material_t calculate_pbr_material_data(
  in FragInfo_t frag,
  in Material mat,
  in vec3 mainColor
) {
  PBRMetallicRoughness_Material_t data;

  // Diffuse / Albedo.
  data.color = mainColor;

  // Emissive.
  vec4 emissive_base = texture(GetTexture(mat.emissive_texture_id), frag.uv);
  data.emissive = mix(vec3(1.0f), emissive_base.xyz, emissive_base.a)
                * mat.emissive_factor
                ;
  // float flickering = pow(sin(1.4 * uFrame.cameraPos_Time.w), 2) + cos(0.7 * uFrame.cameraPos_Time.w);
  // data.emissive *= abs(flickering);

  // Roughness + Metallic.
  {
    const vec4 orm = texture(GetTexture(mat.orm_texture_id), frag.uv);
    data.roughness = mat.roughness_factor * max(orm.y, 1e-3f);
    data.metallic = mat.metallic_factor * orm.z;
  }


  // Ambient Occlusion.
  const float ao = texture(GetTexture(mat.occlusion_texture_id), frag.uv).x;
  data.ao = pow(ao, 1.5);

  // -- fragment derivative materials ---
  {
    // Irradiance.
    vec3 irradiance = vec3(1.0);
    if (has_render_state(RendererFlags_IrradianceBit)) //
    {
      irradiance = texture(uEnvMapIrradiance, frag.N).rgb;
    }
    data.irradiance = irradiance;

    // Roughness based prefiltered specular.
    // (level i was baked for roughness = i / (levelCount - 1), cf. Envmap::computeSpecular)
    const float max_level = float(textureQueryLevels(uEnvMapPrefilterd) - 1);
    const float roughness_level = data.roughness * max_level;
    data.prefiltered = textureLod( uEnvMapPrefilterd, frag.R, roughness_level).rgb;
    // data.prefiltered *= 0.5; //

    // -- might be incorrect --

    // Roughness based BRDF specular values.
    vec2 brdf_uv = vec2(frag.n_dot_v, data.roughness);
    data.BRDF = texture(uSpecularBRDF, brdf_uv).xy;
    data.BRDF = saturate(data.BRDF);
  }

  return data;
}

// ----------------------------------------------------------------------------

void main() {
  FrameData frameData = GetFrameData();
  Material mat = GetMaterial();

  // -------

  /* Diffuse. */
  const vec4 mainColor = sample_DiffuseColor(mat)
                       * mat.diffuse_factor
                       ;

  /* Early Alpha Test. */
  if (constant_kUseAlphaCutoff)
  {
    if (mainColor.a <= mat.alpha_cutoff) {
      discard;
    }
  }

  /* Screen-door fade (instance dissolve + geometry too close to the camera). */
  {
    const float visibility = calculate_visibility(frameData, vPositionWS);
    if (visibility < 1.0 && screen_door_discard(visibility, gl_FragCoord.xy)) {
      discard;
    }
  }

  /* Detailled Normal. */
  const vec3 normalWS = calculate_world_space_normal(
    vNormalWS,
    vTangentWS,
    sample_NormalMap(mat)
  );

  /* Fragment infos.*/
  const FragInfo_t frag = calculate_world_space_frag_info(
    frameData.cameraPos_Time.xyz,
    vPositionWS,
    normalWS,
    vTexcoord
  );

  PBRMetallicRoughness_Material_t pbr_data = calculate_pbr_material_data(
    frag,
    mat,
    mainColor.rgb
  );

  vec3 color = colorize_pbr(frag, pbr_data);
  if (gl_FragCoord.x > 0) {
    // color = vec3(pbr_data.BRDF, 0);
    // [TODO : explore mipmapping issue on specular !]
    // color = pbr_data.prefiltered;
  }

  /* Display transform (exposure + tonemapping), shared with the skybox. */
  color = tonemapDisplayLinear(color, frameData.exposure, int(frameData.tonemapping));

  float alpha = mainColor.a;

  // -------

  fragColor = vec4(color, alpha);
}

// ----------------------------------------------------------------------------