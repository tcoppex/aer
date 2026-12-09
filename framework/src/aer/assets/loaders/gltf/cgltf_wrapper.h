#ifndef AER_ASSETS_PRIVATE_CGLTF_WRAPPER_H_
#define AER_ASSETS_PRIVATE_CGLTF_WRAPPER_H_

/* -------------------------------------------------------------------------- */

extern "C" {

#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wcast-align"
#endif

#include <cgltf.h>

#ifdef __clang__
#pragma clang diagnostic pop
#endif

}

#include "aer/backend/utils.h"
#include "aer/core/geometry/geometry.h"

/* -------------------------------------------------------------------------- */

Geometry::AttributeType ConvertAttributeType(cgltf_attribute const& attribute);

Geometry::AttributeFormat ConvertAttributeFormat(cgltf_accessor const* accessor);

Geometry::IndexFormat ConvertIndexFormat(cgltf_accessor const* accessor);

Geometry::Topology ConvertTopology(cgltf_primitive const& primitive);

VkFilter ConvertMagFilter(cgltf_filter_type glFilter);

VkFilter ConvertMinFilter(cgltf_filter_type glFilter, VkSamplerMipmapMode &mipmapMode);

VkSamplerAddressMode ConvertWrapMode(cgltf_wrap_mode wrap);

VkSamplerCreateInfo ConvertSamplerInfo(cgltf_sampler const& sampler);

/* -------------------------------------------------------------------------- */

#endif // AER_ASSETS_PRIVATE_CGLTF_WRAPPER_H_