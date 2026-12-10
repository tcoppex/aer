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

#include "aer/core/geometry/geometry.h"
#include "aer/assets/asset.h"

/* -------------------------------------------------------------------------- */

Geometry::AttributeType ConvertAttributeType(cgltf_attribute const& attribute);

Geometry::AttributeFormat ConvertAttributeFormat(cgltf_accessor const* accessor);

Geometry::IndexFormat ConvertIndexFormat(cgltf_accessor const* accessor);

Geometry::Topology ConvertTopology(cgltf_primitive const& primitive);

assets::Sampler ConvertSampler(cgltf_sampler const&);

/* -------------------------------------------------------------------------- */

#endif // AER_ASSETS_PRIVATE_CGLTF_WRAPPER_H_