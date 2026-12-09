#ifndef AER_SHADERS_SHARED_LIGHTING_INTEROP_H_
#define AER_SHADERS_SHARED_LIGHTING_INTEROP_H_

#if !defined(SLANG_PUBLIC)
#if defined(__SLANG__)
#define SLANG_PUBLIC public
#else
#define SLANG_PUBLIC
#endif
#endif

// ----------------------------------------------------------------------------

#define LIGHT_TYPE_DIRECTIONAL          0
#define LIGHT_TYPE_POINT                1
#define LIGHT_TYPE_SPOT                 2

#define LIGHTING_TECHNIQUE_BRUTE_FORCE  0

// ----------------------------------------------------------------------------

/* One light, 64 bytes (scalar layout). */
SLANG_PUBLIC
struct LightData {
  SLANG_PUBLIC vec3  position;       // world space (point, spot)
  SLANG_PUBLIC float range;          // influence radius (point, spot)
  SLANG_PUBLIC vec3  intensity;      // linear RGB * intensity : cd (point, spot) or lux (directional)
  SLANG_PUBLIC uint  type;           // LIGHT_TYPE_*
  SLANG_PUBLIC vec3  direction;      // direction the light travels (unit)
  SLANG_PUBLIC float spot_scale;     // spot cone : saturate(cos * scale + offset)^2
  SLANG_PUBLIC float spot_offset;
  SLANG_PUBLIC int   shadow_index;   // (reserved) shadow slot, -1 = none
  SLANG_PUBLIC uint  flags;          // (reserved)
  SLANG_PUBLIC uint  _reserved;
};

/* Per-frame lighting header, followed in memory by the LightData array.
 * Technique specific fields are appended here. */
SLANG_PUBLIC
struct LightingData {
  SLANG_PUBLIC uint64_t lights_address;     // LightData[light_count]
  SLANG_PUBLIC uint64_t grid_address;       // technique specific (0 if unused)
  SLANG_PUBLIC uint64_t indices_address;    // technique specific (0 if unused)
  SLANG_PUBLIC uint     light_count;
  SLANG_PUBLIC uint     directional_count;  // lights [0, directional_count) are directional
  SLANG_PUBLIC uint     technique;          // LIGHTING_TECHNIQUE_*
  SLANG_PUBLIC uint     _pad0;
};

// ----------------------------------------------------------------------------

#endif // AER_SHADERS_SHARED_LIGHTING_INTEROP_H_