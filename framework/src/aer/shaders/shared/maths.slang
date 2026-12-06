// ----------------------------------------------------------------------------
/*
  Shared math helpers (ported from maths.glsl).

  Conventions
  -----------
  * Matrices follow the usual HLSL/Slang convention: mul(M, v), constructors
    take ROWS. The GLSL version built mat3 from *columns*, so the rotation
    matrices below are written with the equivalent rows, and the
    `mat3_from_columns` helper is provided where a basis is built from axes.
  * `saturate` is an intrinsic in Slang, so the custom overloads are gone.
  * Functions are renamed to snake_case, like the other Slang modules.
*/
// ----------------------------------------------------------------------------

module maths;

import constants;

namespace maths {

// ----------------------------------------------------------------------------

public float cbrt(float x) {
  return pow(x, 0.33333);
}

// ----------------------------------------------------------------------------

/* Build a matrix whose columns are c0, c1, c2 (GLSL's mat3(c0, c1, c2)). */
public float3x3 mat3_from_columns(float3 c0, float3 c1, float3 c2) {
  return float3x3(
    c0.x, c1.x, c2.x,
    c0.y, c1.y, c2.y,
    c0.z, c1.z, c2.z
  );
}

public float3x3 mat3_identity() {
  return float3x3(
    1.0, 0.0, 0.0,
    0.0, 1.0, 0.0,
    0.0, 0.0, 1.0
  );
}

// ----------------------------------------------------------------------------

public float3x3 rotation_x(float c, float s) {
  return float3x3(
    1.0, 0.0, 0.0,
    0.0,   c,  -s,
    0.0,   s,   c
  );
}

public float3x3 rotation_y(float c, float s) {
  return float3x3(
      c, 0.0,   s,
    0.0, 1.0, 0.0,
     -s, 0.0,   c
  );
}

public float3x3 rotation_z(float c, float s) {
  return float3x3(
      c,  -s, 0.0,
      s,   c, 0.0,
    0.0, 0.0, 1.0
  );
}

// ----------------------------------------------------------------------------

public float3x3 rotation_x(float radians) {
  return rotation_x(cos(radians), sin(radians));
}

public float3x3 rotation_y(float radians) {
  return rotation_y(cos(radians), sin(radians));
}

public float3x3 rotation_z(float radians) {
  return rotation_z(cos(radians), sin(radians));
}

// ----------------------------------------------------------------------------

/* Rotation matrix taking direction u onto direction v. */
public float3x3 calculate_reorient_matrix(float3 u, float3 v) {
  u = normalize(u);
  v = normalize(v);

  // Handle opposite directions.
  const float dp = dot(u, v);
  if (dp < -0.9999) {
    // Pick any orthogonal vector.
    const float3 ortho = abs(u.x) > 0.1 ? float3(0, 1, 0) : float3(1, 0, 0);
    const float3 axis = normalize(cross(u, ortho));
    const float x = axis.x, y = axis.y, z = axis.z;
    return float3x3(
      -1.0 + 2.0*x*x,  2.0*x*y,        2.0*x*z,
       2.0*x*y,       -1.0 + 2.0*y*y,  2.0*y*z,
       2.0*x*z,        2.0*y*z,       -1.0 + 2.0*z*z
    );
  }

  // Rodrigues' rotation formula.
  // (rows are written as the standard skew-symmetric cross-product matrix [c]x)
  const float3 c = cross(u, v);
  const float3x3 M = float3x3(
      0.0, -c.z,  c.y,
      c.z,  0.0, -c.x,
     -c.y,  c.x,  0.0
  );
  return mat3_identity() + M + mul(M, M) * ((1.0 - dp) / dot(c, c));
}

// ----------------------------------------------------------------------------

/* Orthonormal basis (columns x, y, z) with z along the given axis. */
public float3x3 basis_from_view(float3 z_axis) {
  // Check Y & Z are not colinears.
  float3 y_axis = abs(z_axis.y) < (1.0 - constants::Epsilon) ? float3(0.0, 1.0, 0.0)
                                                               : float3(1.0, 0.0, 0.0);
  float3 x_axis = normalize(cross(y_axis, z_axis));
         y_axis = normalize(cross(z_axis, x_axis));
         z_axis = normalize(z_axis);
  return mat3_from_columns(x_axis, y_axis, z_axis);
}

public void build_tangent_basis(float3 N, out float3 T, out float3 B) {
  if (abs(N.z) < 0.999) {
    T = normalize(cross(N, float3(0, 0, 1)));
  } else {
    T = normalize(cross(N, float3(0, 1, 0)));
  }
  B = cross(N, T);
}

// ----------------------------------------------------------------------------

/* Return a view direction from uv coordinates and a cubemap face id. */
public float3 cubemap_view_direction(float u, float v, int faceId) {
  u = 2.0 * u - 1.0;
  v = 2.0 * v - 1.0;
  const float3 texeldirs[6] = {
    float3( +1.0, -v, -u),  // +X
    float3( -1.0, -v, +u),  // -X
    float3( +u, +1.0, +v),  // +Y
    float3( +u, -1.0, -v),  // -Y
    float3( +u, -v, +1.0),  // +Z
    float3( -u, -v, -1.0),  // -Z
  };
  return normalize(texeldirs[faceId]);
}

/* Return a view direction from a compute kernel coordinates, coords.z is the face id. */
public float3 cubemap_view_direction(int3 coords, int resolution) {
  const float texelSize = 1.0 / float(resolution);
  const float u = (float(coords.x) + 0.5) * texelSize;
  const float v = (float(coords.y) + 0.5) * texelSize;
  return cubemap_view_direction(u, v, coords.z);
}

// ----------------------------------------------------------------------------

/* Return spherical coordinates from a cubemap view direction. */
public float2 cubemap_to_spherical_coords(float3 view) {
  const float2 kInvPi = float2(0.15915494, 0.318309886);
  const float2 uv = float2(atan2(-view.z, view.x), asin(-view.y));
  return fma(uv, kInvPi, float2(0.5));
}

// ----------------------------------------------------------------------------

public float2 trig_angle(float radians) {
  return float2(cos(radians), sin(radians));
}

public float2 update_trig_angle(float2 base, float2 delta, float s) {
  return float2(
    base.x * delta.x - s * base.y * delta.y,  // cos(a +/- b) = cos(a)*cos(b) -/+ sin(a)*sin(b)
    base.y * delta.x + s * base.x * delta.y   // sin(a +/- b) = sin(a)*cos(b) +/- cos(a)*sin(b)
  );
}

public float2 inc_trig_angle(float2 base, float2 delta) {
  return update_trig_angle(base, delta, +1.0);
}

public float2 dec_trig_angle(float2 base, float2 delta) {
  return update_trig_angle(base, delta, -1.0);
}

// ----------------------------------------------------------------------------

public float triangle_area(float3 A, float3 B, float3 C) {
  const float3 AB = B - A;
  const float3 AC = C - A;
  const float lenCP = sqrt(dot(AC, AC) - dot(AC, AB));
  return 0.5 * lenCP * length(AB);
}

// ----------------------------------------------------------------------------

// Generate stochastic coordinates in a triangle.
// ref. Greg Turk, "Graphics Gems", Academic Press, 1990
public float4 sample_triangle(float4 p0, float4 p1, float4 p2, float2 st) {
  st.y = sqrt(st.y);
  const float3 coords = float3(
    1.0 - st.y,
    (1.0 - st.x) * st.y,
    st.x * st.y
  );
  return p0 * coords.x + p1 * coords.y + p2 * coords.z;
}

// faster alternative.
public float4 sample_triangle2(float4 p0, float4 p1, float4 p2, float2 st) {
  if ((st.x + st.y) > 1.0) {
    st.x = max(st.x, st.y);
    st.y = min(st.x, st.y);
    st.x = 1.0 - st.x;
  }
  const float3 coords = float3(st.xy, 1.0 - (st.x + st.y));
  return p0 * coords.x + p1 * coords.y + p2 * coords.z;
}

// ----------------------------------------------------------------------------

// Sample a disk from 2 stochastic values.
public float3 sample_disk(float radius, float2 rn) {
  const float r = radius * rn.x;
  const float theta = constants::TwoPi * rn.y;
  return float3(r * cos(theta), 0.0, r * sin(theta));
}

// ----------------------------------------------------------------------------

// Sample a disk evenly for a given samples size.
// ref : http://blog.marmakoide.org/?p=1
public float3 sample_disk_even(float radius, uint id, uint total) {
  const float theta = float(id) * constants::GoldenAngle;
  const float r = radius * sqrt(float(id) / float(total));
  return r * float3(cos(theta), 0, sin(theta));
}

// ----------------------------------------------------------------------------

// Sample a ball (interior & surface of a sphere) from 3 stochastic values.
// ref : so@5408276
public float3 sample_sphere_in(float radius, float3 rn) {
  const float costheta = 2.0 * rn.x - 1.0;
  const float phi = constants::TwoPi * rn.y;
  const float theta = acos(costheta);
  const float r = radius * cbrt(rn.z);
  const float s = sin(theta);
  return r * float3(s * cos(phi), s * sin(phi), costheta);
}

// ----------------------------------------------------------------------------

// Sample a sphere surface from 2 stochastic values.
// ref : https://www.cs.cmu.edu/~mws/rpos.html
//       https://gist.github.com/dinob0t/9597525
public float3 sample_sphere_out(float radius, float2 rn) {
  const float theta = constants::TwoPi * rn.x;
  const float z = radius * (2.0 * rn.y - 1.0);
  const float r = sqrt(radius * radius - z * z);
  return float3(r * cos(theta), r * sin(theta), z);
}

// ----------------------------------------------------------------------------

// Samples points on an hemisphere using the Hammersley point set.
// ref : https://web.archive.org/web/20240707031450/ +
//       http://holger.dammertz.org/stuff/notes_HammersleyOnHemisphere.html
public float radical_inverse_vdc(uint bits) {
  bits = (bits << 16u) | (bits >> 16u);
  bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
  bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
  bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
  bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
  return float(bits) * 2.3283064365386963e-10; // / 0x100000000
}

public float2 hammersley2d(int i, float inv_N) {
  return float2((float(i) + 0.5) * inv_N, radical_inverse_vdc(uint(i + 1)));
}

public float3 sample_hemisphere_uniform(float2 u) {
  const float cosTheta = 1.0 - u.x;
  const float sinTheta = sqrt(1.0 - cosTheta * cosTheta);
  const float phi = constants::TwoPi * u.y;
  return float3(cos(phi) * sinTheta, sin(phi) * sinTheta, cosTheta);
}

public float3 sample_hemisphere_cosine(float2 u) {
  const float r = sqrt(u.x);
  const float theta = constants::TwoPi * u.y;
  return float3(r * cos(theta), r * sin(theta), sqrt(max(0.0, 1.0 - u.x)));
}

// ----------------------------------------------------------------------------

// Sample an hemisphere using Hammersley pointset on a roughness dependant specular lobe
// and return it as a direction vector in world space.
// [potentially incorrect, use roughness squared instead of roughness]
public float3 fast_importance_sample_ggx(float3x3 basis_ws, float2 pt, float roughness_sqr) {
  const float a = roughness_sqr * roughness_sqr * pt.y;
  const float u = a / (1.0 + a - pt.y);
  const float v = pt.x;
  return normalize(mul(basis_ws, sample_hemisphere_cosine(float2(u, v))));
}

// [flatten up version]
public float3 importance_sample_ggx(float3x3 basis_ws, float2 xi, float roughness) {
  const float a = roughness * roughness;
  const float phi = constants::TwoPi * xi.x;
  const float cosTheta = sqrt((1.0 - xi.y) / (1.0 + (a * a - 1.0) * xi.y));
  const float sinTheta = sqrt(1.0 - cosTheta * cosTheta);
  const float3 H = float3(cos(phi) * sinTheta, sin(phi) * sinTheta, cosTheta);
  return normalize(mul(basis_ws, H));
}

// ----------------------------------------------------------------------------

// (GLSL: vU * mHermit * B with column-built matrices, hence mul(M, v) here.)
public float4 hermite_mix(float3 p0, float3 p1, float3 t0, float3 t1, float u) {
  const float4x4 mHermit = float4x4(
    float4( 2.0, -3.0, 0.0, 1.0),
    float4(-2.0,  3.0, 0.0, 0.0),
    float4( 1.0, -2.0, 1.0, 0.0),
    float4( 1.0, -1.0, 0.0, 0.0)
  );

  const float4 vU = float4(u * u * u, u * u, u, 1.0);

  const float4x4 B = float4x4(
    float4(p0.x, p1.x, t0.x, t1.x),
    float4(p0.y, p1.y, t0.y, t1.y),
    float4(p0.z, p1.z, t0.z, t1.z),
    float4(1.0, 1.0, 0.0, 0.0)
  );

  return mul(B, mul(mHermit, vU));
}

// ----------------------------------------------------------------------------

// Map a range from [edge0, edge1] to [0, 1].
public float maprange(float edge0, float edge1, float x) {
  return clamp((x - edge0) / (edge1 - edge0), 0.0, 1.0);
}

// ----------------------------------------------------------------------------

// Map a value to smoothly peak at edge in [0, 1].
public float smoothcurve(float edge, float x) {
  return smoothstep(0.0, edge, x) - smoothstep(edge, 1.0, x);
}

// ----------------------------------------------------------------------------

public float ease_in_quad(float x) {
  return x * x;
}

public float ease_out_quad(float x) {
  return x * (2.0 - x);
}

// ----------------------------------------------------------------------------

// https://www.desmos.com/calculator/3lchecue5l

public float ease_in_circ(float x) {
  return 1.0 - sqrt(1.0 - x * x);
}

public float ease_out_circ(float x) {
  return sqrt(x * (2.0 - x));
}

public float ease_in_out_circ(float edge, float x) {
  return lerp(ease_in_circ(x), ease_out_circ(x), edge);
}

// ----------------------------------------------------------------------------

// Higher order smoothstep.
public float smoothstep2(float edge0, float edge1, float x) {
  const float t = maprange(edge0, edge1, x);
  return t * t * t * (10.0 + t * (-15.0 + 6.0 * t));
}

// ----------------------------------------------------------------------------

public float gaussian(float sigma, float x_mu) {
  return exp(-(x_mu * x_mu) / (2.0 * sigma * sigma)) / (2.5066282 * abs(sigma));
}

public float3 gaussian(float3 sigma, float3 x_mu) {
  return exp(-(x_mu * x_mu) / (2.0 * sigma * sigma)) / (2.5066282 * abs(sigma));
}

// ----------------------------------------------------------------------------

// Normal Encoding / Decoding.
// ref: https://aras-p.info/texts/CompactNormalStorage.html

public float2 encode_normal(float3 n) {
  const float p = sqrt(n.z * 8.0 + 8.0);
  return n.xy / p + 0.5;
}

public float3 decode_normal(float2 encoded) {
  const float2 f_encoded = 4.0 * encoded - 2.0;
  const float f = dot(f_encoded, f_encoded);
  const float g = sqrt(1.0 - f / 4.0);
  float3 n;
  n.xy = f_encoded * g;
  n.z  = 1.0 - 0.5 * f;
  return normalize(n);
}

// ----------------------------------------------------------------------------

} // namespace maths
