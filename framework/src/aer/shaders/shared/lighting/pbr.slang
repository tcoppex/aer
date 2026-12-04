module pbr;

import shared.constants;
import shared.lighting.lighting;

namespace pbr {

// ----------------------------------------------------------------------------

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

float3 brdf_cook_torrance(
  float n_dot_h, float n_dot_l, float n_dot_v, float3 F, float roughness_sqr
) {
  let NDF = ndf_GGX(n_dot_h, roughness_sqr);
  let G   = gf_SmithGGX(n_dot_v, n_dot_l, roughness_sqr);
  let den = 4.0 * n_dot_v * n_dot_l;
  return (NDF * G * F) / max(den, constants::Epsilon);
}

// ----------------------------------------------------------------------------

/* Parameters of the BRDF, derived once per fragment. */
struct BRDF {
  float3 albedo;
  float3 F0;
  float  roughness_sqr;
};

BRDF make_brdf(Surface s) {
  BRDF b;
  b.albedo        = (1.0 - s.metallic) * s.color;
  b.F0            = lerp(float3(0.04), s.color, s.metallic); // (dielectrics reflect ~4%)
  b.roughness_sqr = s.roughness * s.roughness;
  return b;
}

/* Reflected radiance toward the viewer for one light (Lambert + Cook-Torrance). */
float3 reflected_radiance(BRDF brdf, lighting::FragInfo frag, LightData light) {
  let incident = lighting::incident_light(light, frag.P);

  let n_dot_l = max(dot(frag.N, incident.L), 0.0);
  if (n_dot_l <= 0.0) {
    return float3(0.0);
  }

  let H         = normalize(incident.L + frag.V);
  let n_dot_h   = max(dot(frag.N, H), 0.0);
  let cos_theta = max(dot(H, frag.V), 0.0);

  let F  = f_Schlick(cos_theta, brdf.F0);
  let kD = (1.0 - F) * brdf.albedo / constants::Pi;
  let kS = brdf_cook_torrance(n_dot_h, n_dot_l, frag.n_dot_v, F, brdf.roughness_sqr);

  return (kD + kS) * incident.radiance * n_dot_l;
}

// ----------------------------------------------------------------------------

/* Shade a fragment : direct lighting + IBL ambient + emissive. */
public float3 shade<G : lighting::ILightGrid>(
  G grid, lighting::FragInfo frag, Surface mat
) {
  let brdf = make_brdf(mat);

  float3 L0 = float3(0.0);

  // Directional lights, always applied.
  for (uint i = 0u; i < grid.directional_count(); ++i) {
    L0 += reflected_radiance(brdf, frag, grid.directional(i));
  }

  // Positional lights, as selected by the grid.
  let range = grid.locate(frag);
  for (uint i = 0u; i < range.count; ++i) {
    L0 += reflected_radiance(brdf, frag, grid.positional(range.first + i));
  }

  // Image based lighting (split sum).
  let specular_albedo = brdf.F0 * mat.BRDF.x + mat.BRDF.y;
  let diffuse_ibl     = mat.irradiance  * (1.0 - specular_albedo) * brdf.albedo;
  let specular_ibl    = mat.prefiltered * specular_albedo;
  let ambient         = (diffuse_ibl + specular_ibl) * mat.ao;

  return L0 + ambient + mat.emissive;
}

} // namespace pbr
