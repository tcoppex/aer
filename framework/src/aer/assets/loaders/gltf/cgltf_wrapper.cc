#include "aer/assets/loaders/gltf/cgltf_wrapper.h"

#include <cassert>
#include "aer/core/logger.h"

/* -------------------------------------------------------------------------- */

Geometry::AttributeType ConvertAttributeType(cgltf_attribute const& attribute) {
  if (attribute.index != 0u) [[unlikely]] {
    // LOGD("[GLTF] Unsupported multiple attribute of same type {}.", attribute.name);
    return Geometry::AttributeType::kUnknown;
  }

  switch (attribute.type) {
    case cgltf_attribute_type_position:
      return Geometry::AttributeType::Position;

    case cgltf_attribute_type_texcoord:
      return Geometry::AttributeType::Texcoord;

    case cgltf_attribute_type_normal:
      return Geometry::AttributeType::Normal;

    case cgltf_attribute_type_tangent:
      return Geometry::AttributeType::Tangent;

    case cgltf_attribute_type_joints:
      return Geometry::AttributeType::Joints;

    case cgltf_attribute_type_weights:
      return Geometry::AttributeType::Weights;

    default:
      LOGD("[GLTF] Unsupported attribute type {}.", attribute.name);
      return Geometry::AttributeType::kUnknown;
  }
}

Geometry::AttributeFormat ConvertAttributeFormat(cgltf_accessor const* accessor) {
  switch (accessor->type) {
    case cgltf_type_vec4:
      switch (accessor->component_type) {
        case cgltf_component_type_r_32f:
          return Geometry::AttributeFormat::RGBA_F32;

        case cgltf_component_type_r_32u:
          return Geometry::AttributeFormat::RGBA_U32;

        case cgltf_component_type_r_16u:
          return Geometry::AttributeFormat::RGBA_U16;

        default:
          LOGD("[GLTF] Unsupported accessor vec4 format {}", int(accessor->component_type));
          return Geometry::AttributeFormat::kUnknown;
      }

    case cgltf_type_vec3:
      assert(accessor->component_type == cgltf_component_type_r_32f);
      return Geometry::AttributeFormat::RGB_F32;

    case cgltf_type_vec2:
      assert(accessor->component_type == cgltf_component_type_r_32f);
      return Geometry::AttributeFormat::RG_F32;

    default:
      LOGD("[GLTF] Unsupported accessor format.");
      return Geometry::AttributeFormat::kUnknown;
  }
}

Geometry::IndexFormat ConvertIndexFormat(cgltf_accessor const* accessor) {
  if (accessor->type == cgltf_type_scalar) [[likely]] {
    if (accessor->component_type == cgltf_component_type_r_32u) {
      return Geometry::IndexFormat::U32;
    }
    else if (accessor->component_type == cgltf_component_type_r_16u) {
      return Geometry::IndexFormat::U16;
    } else if (accessor->component_type == cgltf_component_type_r_8u) {
      return Geometry::IndexFormat::U8;
    } else {
      LOGD("[GLTF] Unsupported component_type {}.", int(accessor->component_type));
    }
  } else {
    LOGD("[GLTF] Unsupported index type {}.", int(accessor->type));
  }

  return Geometry::IndexFormat::kUnknown;
}

Geometry::Topology ConvertTopology(cgltf_primitive const& primitive) {
  switch (primitive.type) {
    case cgltf_primitive_type_triangles:
      return Geometry::Topology::TriangleList;

    case cgltf_primitive_type_triangle_strip:
      return Geometry::Topology::TriangleStrip;

    case cgltf_primitive_type_points:
      return Geometry::Topology::PointList;

    default:
      return Geometry::Topology::kUnknown;
  }
}

/* -------------------------------------------------------------------------- */

namespace {

using namespace assets;

FilterMode ConvertMagFilter(cgltf_filter_type f) {
  switch (f) {
    case cgltf_filter_type_nearest: return FilterMode::Nearest;
    case cgltf_filter_type_linear:  return FilterMode::Linear;
    default:                        return FilterMode::Linear;  // glTF default
  }
}

void ConvertMinFilter(cgltf_filter_type f, FilterMode& min, MipmapMode& mip) {
  switch (f) {
    case cgltf_filter_type_nearest:
      min = FilterMode::Nearest;
      mip = MipmapMode::None;
    break;

    case cgltf_filter_type_linear:
      min = FilterMode::Linear;
      mip = MipmapMode::None;
    break;

    case cgltf_filter_type_nearest_mipmap_nearest:
      min = FilterMode::Nearest;
      mip = MipmapMode::Nearest;
    break;

    case cgltf_filter_type_linear_mipmap_nearest:
      min = FilterMode::Linear;
      mip = MipmapMode::Nearest;
    break;

    case cgltf_filter_type_nearest_mipmap_linear:
      min = FilterMode::Nearest;
      mip = MipmapMode::Linear;
    break;

    default:
      min = FilterMode::Linear;
      mip = MipmapMode::Linear;
    break;
  }
}

AddressMode ConvertWrapMode(cgltf_wrap_mode wrap) {
  switch (wrap) {
    case cgltf_wrap_mode_clamp_to_edge:   return AddressMode::ClampToEdge;
    case cgltf_wrap_mode_mirrored_repeat: return AddressMode::MirroredRepeat;
    case cgltf_wrap_mode_repeat:          return AddressMode::Repeat;
    default:                              return AddressMode::Repeat;
  }
}

} // namespace ""

assets::Sampler ConvertSampler(cgltf_sampler const& gl_sampler) {
  auto sampler = assets::Sampler{
    .mag    = ConvertMagFilter(gl_sampler.mag_filter),
    .wrap_u = ConvertWrapMode(gl_sampler.wrap_s),
    .wrap_v = ConvertWrapMode(gl_sampler.wrap_t),
    .custom = true
  };
  ConvertMinFilter(gl_sampler.min_filter, sampler.min, sampler.mipmap);
  return sampler;
}

/* -------------------------------------------------------------------------- */
