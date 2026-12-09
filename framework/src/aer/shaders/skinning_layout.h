#ifndef AER_SHADERS_SKIN_LAYOUT_H_
#define AER_SHADERS_SKIN_LAYOUT_H_

#include <cstddef>
#include <cstdint>

#include "aer/core/geometry/geometry.h"

namespace skinning_shader_interop {
#include "aer/shaders/skinning/interop.h"
}

/* -------------------------------------------------------------------------- */

//
// Skinning data of a vertex (4 influences max, from JOINTS_0 / WEIGHTS_0).
//
struct SkinningLayout : skinning_shader_interop::SkinVertex {
  static constexpr uint32_t kMaxInfluences{4u};

  // uint32_t joints[kMaxInfluences]{};   // indices in Skeleton joints
  // float    weights[kMaxInfluences]{};  // normalized (sum to one)

  [[nodiscard]]
  static
  Geometry::AttributeInfoMap GetAttributeInfoMap() {
    return {
      {
        Geometry::AttributeType::Joints,
        {
          .format = Geometry::AttributeFormat::RGBA_U32,
          .offset = offsetof(SkinningLayout, joints),
          .stride = sizeof(SkinningLayout),
        }
      },
      {
        Geometry::AttributeType::Weights,
        {
          .format = Geometry::AttributeFormat::RGBA_F32,
          .offset = offsetof(SkinningLayout, weights),
          .stride = sizeof(SkinningLayout),
        }
      },
    };
  }
};

static_assert(sizeof(SkinningLayout) == 32u,
  "SkinningLayout must stay tightly packed."
);

// ----------------------------------------------------------------------------

using MorphDelta = skinning_shader_interop::MorphDelta;

static_assert(sizeof(MorphDelta) == 32u,
  "MorphDelta must stay tightly packed."
);

/* -------------------------------------------------------------------------- */

#endif // AER_SHADERS_SKIN_LAYOUT_H_
