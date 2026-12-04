module lighting;

#include <material/interop.h>          // (slang typealiases: vec3, vec4...)
#include <shared/lighting/interop.h>   // LightData, LightingData, LIGHT_TYPE_*

import shared.constants;

namespace lighting {

// ----------------------------------------------------------------------------

public enum class LightType : uint {
  Directional = LIGHT_TYPE_DIRECTIONAL,
  Point       = LIGHT_TYPE_POINT,
  Spot        = LIGHT_TYPE_SPOT,
}

/* Geometric data of the shaded fragment. */
public struct FragInfo {
  public float3 P;        // position (world)
  public float3 N;        // normal
  public float3 V;        // to viewer
  public float3 R;        // reflect(-V, N)
  public float2 uv;
  public float  n_dot_v;  // saturated
};

// ----------------------------------------------------------------------------

/* Light as seen from a fragment. */
public struct Incident {
  public float3 L;          // fragment to light (unit)
  public float3 radiance;   // incident illuminance, attenuated
};

// Smooth finite-range window (cf. Karis, UE4) : saturate(1 - (d/r)^4)^2
float range_window(float d_sqr, float range) {
  let x = d_sqr / max(range * range, constants::Epsilon);
  let w = saturate(1.0 - x * x);
  return w * w;
}

public Incident incident_light(LightData light, float3 P) {
  Incident o;

  let type = (LightType)light.type;
  if (type == LightType::Directional) {
    o.L        = -light.direction;
    o.radiance = light.intensity;
    return o;
  }

  let to_light = light.position - P;
  let d_sqr    = max(dot(to_light, to_light), constants::Epsilon);

  var attenuation = range_window(d_sqr, light.range) / d_sqr;
  o.L = to_light * rsqrt(d_sqr);

  if (type == LightType::Spot) {
    let cos_angle = dot(light.direction, -o.L);
    let s = saturate(cos_angle * light.spot_scale + light.spot_offset);
    attenuation *= s * s;
  }

  o.radiance = light.intensity * attenuation;
  return o;
}

// ----------------------------------------------------------------------------
// Light grids : how a fragment finds the lights that may affect it.
// (the shading loop is generic over them)

public struct LightRange {
  public uint first;
  public uint count;
};

public interface ILightGrid {
  /// Directional lights are not culled, they always apply.
  uint directional_count();
  LightData directional(uint i);

  /// Positional (point / spot) lights that may affect the fragment :
  /// slots [first, first + count).
  LightRange locate(FragInfo frag);
  LightData positional(uint slot);
}

/// No culling : every positional light is tested by every fragment.
public struct BruteForceGrid : ILightGrid {
  LightingData* data;

  public __init(LightingData* data) {
    this.data = data;
  }

  LightData* lights() {
    return (LightData*)data->lights_address;
  }

  public uint directional_count() {
    return data->directional_count;
  }

  public LightData directional(uint i) {
    return lights()[i];
  }

  public LightRange locate(FragInfo frag) {
    LightRange r;
    r.first = 0u;
    r.count = data->light_count - data->directional_count;
    return r;
  }

  public LightData positional(uint slot) {
    return lights()[data->directional_count + slot];
  }
}

} // namespace lighting