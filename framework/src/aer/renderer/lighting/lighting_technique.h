#ifndef AER_RENDERER_LIGHTING_LIGHTING_TECHNIQUE_H_
#define AER_RENDERER_LIGHTING_LIGHTING_TECHNIQUE_H_

#include "aer/core/common.h"

namespace lighting_shader_interop {
#include "aer/shaders/shared/lighting/interop.h"
}

class RenderContext;

/* -------------------------------------------------------------------------- */

///
/// How the lights of a frame are made available to the fragments.
///
/// The LightManager owns the light list itself, a technique owns whatever
/// extra GPU data it needs (cluster grid, index lists...) and publishes it
/// through the per-frame LightingData header.
///
class LightingTechnique {
 public:
  virtual ~LightingTechnique() = default;

  [[nodiscard]]
  virtual char const* name() const = 0;

  [[nodiscard]]
  virtual uint32_t id() const = 0;

  virtual bool setup(RenderContext const&, uint32_t frames_in_flight) {
    return true;
  }

  virtual void release() {}

  virtual void fillLightingData(
    lighting_shader_interop::LightingData&,
    uint32_t ring_slot
  ) const {}
};

// ----------------------------------------------------------------------------

/* Every fragment tests every light : no extra data. */
class BruteForceLighting final : public LightingTechnique {
 public:
  char const* name() const final {
    return "[debug] Brute force";
  }

  uint32_t id() const final {
    return LIGHTING_TECHNIQUE_BRUTE_FORCE;
  }
};

/* -------------------------------------------------------------------------- */

#endif // AER_RENDERER_LIGHTING_LIGHTING_TECHNIQUE_H_
