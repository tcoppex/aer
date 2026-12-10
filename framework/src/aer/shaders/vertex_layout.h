#ifndef AER_SHADERS_VERTEX_LAYOUT_H_
#define AER_SHADERS_VERTEX_LAYOUT_H_

#include "aer/core/math/math.h"
#include "aer/core/geometry/geometry.h"

namespace material_shader_interop {
#include "aer/shaders/material/interop.h"
}

/* -------------------------------------------------------------------------- */

//
// Internal interleaved vertex structure used when bRestructureAttribs is set to true.
// (Used for main topological attributes, others attributes should reside on different buffers,
//    eg. extra uvs, colors, skin weights, morph targets, ...)
//
struct VertexLayout : material_shader_interop::Vertex {
  // vec3 position; float _pad0[1];
  // vec3 normal;   float _pad1[1];
  // vec4 tangent;
  // vec2 texcoord; float _pad2[2];

  [[nodiscard]]
  static
  Geometry::AttributeInfoMap GetAttributeInfoMap() {
    return {
      {
        Geometry::AttributeType::Position,
        {
          .format = Geometry::AttributeFormat::RGB_F32,
          .offset = offsetof(VertexLayout, position),
          .stride = sizeof(VertexLayout),
        }
      },
      {
        Geometry::AttributeType::Normal,
        {
          .format = Geometry::AttributeFormat::RGB_F32,
          .offset = offsetof(VertexLayout, normal),
          .stride = sizeof(VertexLayout),
        }
      },
      {
        Geometry::AttributeType::Tangent,
        {
          .format = Geometry::AttributeFormat::RGBA_F32,
          .offset = offsetof(VertexLayout, tangent),
          .stride = sizeof(VertexLayout),
        }
      },
      {
        Geometry::AttributeType::Texcoord,
        {
          .format = Geometry::AttributeFormat::RG_F32,
          .offset = offsetof(VertexLayout, texcoord),
          .stride = sizeof(VertexLayout),
        }
      },
    };
  }

  [[nodiscard]]
  static
  Geometry::AttributeOffsetMap GetAttributeOffsetMap(uint64_t buffer_offset) {
    return {
      { Geometry::AttributeType::Position,  buffer_offset },
      { Geometry::AttributeType::Normal,    buffer_offset },
      { Geometry::AttributeType::Tangent,   buffer_offset },
      { Geometry::AttributeType::Texcoord,  buffer_offset },
    };
  }

  [[nodiscard]]
  static
  Geometry::AttributeLocationMap GetDefaultAttributeLocationMap() {
    return {
      { Geometry::AttributeType::Position, material_shader_interop::kAttribLocation_Position },
      { Geometry::AttributeType::Normal,   material_shader_interop::kAttribLocation_Normal },
      { Geometry::AttributeType::Tangent,  material_shader_interop::kAttribLocation_Tangent }, //
      { Geometry::AttributeType::Texcoord, material_shader_interop::kAttribLocation_Texcoord },
    };
  };

 public:
  void applyTransform(mat4 const& matrix) {
    position = lina::to_vec3(lina::mul(matrix, lina::to_vec4(position, 1.0f)));
    auto const normalMatrix = lina::to_mat3(matrix);
    normal = lina::normalize(lina::mul(normalMatrix, normal));
    auto const t3 = lina::mul(normalMatrix, lina::to_vec3(tangent));
    tangent = vec4(lina::normalize(t3), tangent.w);
  }
};

/* -------------------------------------------------------------------------- */

#endif // AER_SHADERS_VERTEX_LAYOUT_H_