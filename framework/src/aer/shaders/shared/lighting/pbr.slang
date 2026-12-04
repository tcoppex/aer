module pbr;

#include <material/interop.h>          // (slang typealiases: vec3, vec4...)
#include <shared/lighting/interop.h>   // LightInfo_t, LIGHT_TYPE_*

import shared.constants;

namespace pbr {

// ----------------------------------------------------------------------------

/* Geometric data of the shaded fragment. */
public struct FragInfo {
  public float3 P;        // position (world)
  public float3 N;        // normal
  public float3 V;        // to viewer
  public float3 R;        // reflect(-V, N)
  public float2 uv;
  public float  n_dot_v;  // saturated
};

/* Material evaluated at the fragment. */
public struct Surface {
  public float3 color;
  public float3 emissive;
  public float  roughness;
  public float  metallic;
  public float3 irradiance;
  public float3 prefiltered;
  public float2 BRDF;
  public float  ao;
};

// ----------------------------------------------------------------------------

struct FragLight {
  float3 L;           // fragment to light (normalized)
  float3 H;           // half vector (normalized)
  float  n_dot_l;
  float  n_dot_h;
  float3 radiance;    // color after attenuation
};

FragLight get_fraglight_params(LightInfo_t info, FragInfo frag) {
  float3 L        = float3(0.0, 1.0, 0.0);
  float3 radiance = float3(0.1);               // (debug, unsupported types)

  let type = int(info.position.w);
  if (type == LIGHT_TYPE_POINT) {
    let to_light = info.position.xyz - frag.P;
    let d_sqr    = max(dot(to_light, to_light), constants::Epsilon);
    L        = to_light * rsqrt(d_sqr);
    radiance = info.color.rgb / d_sqr;
  } else if (type == LIGHT_TYPE_DIRECTIONAL) {
    L        = -info.direction.xyz;              // (assumed normalized)
    radiance = info.color.rgb;
  }

  FragLight light;
  light.L        = L;
  light.radiance = radiance * info.color.w;     // intensity
  light.H        = normalize(L + frag.V);
  light.n_dot_l  = max(dot(frag.N, L), 0.0);
  light.n_dot_h  = max(dot(frag.N, light.H), 0.0);
  return light;
}

// ----------------------------------------------------------------------------
// Cook-Torrance specular microfacet model (GGX / Smith / Schlick).

float ndf_GGX(float n_dot_h, float roughness_sqr) {
  let d   = n_dot_h * n_dot_h * (roughness_sqr - 1.0) + 1.0;
  let den = d * d * constants::Pi;
  return roughness_sqr / max(den, constants::Epsilon);
}

float gf_SchlickGGX(float n_dot_v, float roughness_sqr) {
  let den = n_dot_v * (1.0 - roughness_sqr) + roughness_sqr;
  return n_dot_v / max(den, constants::Epsilon);
}

public
float gf_SmithGGX(float n_dot_v, float n_dot_l, float roughness_sqr) {
  return gf_SchlickGGX(n_dot_v, roughness_sqr)
       * gf_SchlickGGX(n_dot_l, roughness_sqr);
}

float3 f_Schlick(float cos_theta, float3 f0) {
  return lerp(float3(pow(1.0 - cos_theta, 5.0)), float3(1.0), f0);
}

float3 brdf_cook_torrance(FragLight light, float n_dot_v, float3 F, float roughness_sqr) {
  let NDF = ndf_GGX(light.n_dot_h, roughness_sqr);
  let G   = gf_SmithGGX(n_dot_v, light.n_dot_l, roughness_sqr);
  let den = 4.0 * n_dot_v * light.n_dot_l;
  return (NDF * G * F) / max(den, constants::Epsilon);
}

// ----------------------------------------------------------------------------

LightInfo_t make_debug_light(float3 position, int type, float4 color) {
  LightInfo_t l;
  l.position  = float4(position, float(type));
  l.direction = float4(-normalize(position), 1.0);
  l.color     = color;
  l.params    = float4(0.0);
  return l;
}

/* Shade a fragment : direct lighting + IBL ambient + emissive. */
public float3 shade(FragInfo frag, Surface mat) {
  // [temporary] hardcoded lights, to be replaced by the light buffer.
  const int kNumLights = 1;
  LightInfo_t lights[4];
  lights[0] = make_debug_light(float3(-5.0, 10.0, 10.0),  LIGHT_TYPE_DIRECTIONAL, float4(1.0, 1.0, 1.0, 1.0));
  lights[1] = make_debug_light(float3( 0.0,  0.0,  0.0),  LIGHT_TYPE_POINT,       float4(1.0, 0.0, 0.0, 10.0));
  lights[2] = make_debug_light(float3( 4.0, -5.0,  8.0),  LIGHT_TYPE_POINT,       float4(0.0, 1.0, 0.0, 10.0));
  lights[3] = make_debug_light(float3(-10.0, 15.0, -6.0), LIGHT_TYPE_POINT,       float4(0.1, 0.1, 1.0, 50.0));

  // BRDF parameters.
  let albedo        = (1.0 - mat.metallic) * mat.color;
  let F0            = lerp(float3(0.04), mat.color, mat.metallic);
  let roughness_sqr = mat.roughness * mat.roughness;
  let kD_factor     = albedo / constants::Pi;

  float3 L0 = float3(0.0);
  for (int i = 0; i < kNumLights; ++i) {
    let light = get_fraglight_params(lights[i], frag);

    let cos_theta = max(dot(light.H, frag.V), 0.0);
    let F  = f_Schlick(cos_theta, F0);
    let kD = (1.0 - F) * kD_factor;
    let kS = brdf_cook_torrance(light, frag.n_dot_v, F, roughness_sqr);

    L0 += (kD + kS) * light.radiance * light.n_dot_l;
  }

  // Image based lighting (split sum).
  let specular_albedo = F0 * mat.BRDF.x + mat.BRDF.y;
  let diffuse_ibl     = mat.irradiance  * (1.0 - specular_albedo) * albedo;
  let specular_ibl    = mat.prefiltered * specular_albedo;
  let ambient         = (diffuse_ibl + specular_ibl) * mat.ao;

  return L0 + ambient + mat.emissive;
}

} // namespace pbr