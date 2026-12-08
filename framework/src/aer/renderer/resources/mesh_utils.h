#ifndef AER_RENDERER_RESOURCES_MESH_UTILS_H_
#define AER_RENDERER_RESOURCES_MESH_UTILS_H_

#include "aer/core/common.h"
#include "aer/platform/vulkan/types.h"

#include "aer/scene/geometry.h"
#include "aer/scene/vertex_layout.h"

/* -------------------------------------------------------------------------- */

/* Utilities to translate Geometry types to Vulkan. */

[[nodiscard]]
VkFormat ToVkFormat(Geometry::AttributeFormat f);

[[nodiscard]]
VkIndexType ToVkIndexType(Geometry::IndexFormat f);

[[nodiscard]]
VkPrimitiveTopology ToVkPrimitiveTopology(Geometry::Topology t);

[[nodiscard]]
VertexInputDescriptor CreateVertexInputDescriptor(
  Geometry const& geo,
  uint64_t base_vertex_offset,
  Geometry::AttributeOffsetMap const& attribute_to_offset,
  Geometry::AttributeLocationMap const& attribute_to_location
);

/* Static pipeline vertex input for a geometry primitive: one binding per distinct
 * buffer offset (attributes sharing an offset are interleaved). Bindings come in
 * ascending offset order, the same order as CreateVertexInputDescriptor. */
[[nodiscard]]
VertexBufferDescriptors CreatePipelineVertexBufferDescriptors(
  Geometry const& geo,
  Geometry::AttributeLocationMap const& attribute_to_location,
  uint32_t primitive_index = 0u
);

/* -------------------------------------------------------------------------- */

/* Vulkan vertex input / pipeline buffers of a geometry laid out as `VertexInternal_t`. */

[[nodiscard]]
inline
VertexInputDescriptor GetVertexInputDescriptor(
  Geometry const& geo,
  uint64_t base_vertex_offset,
  uint64_t buffer_offset
) {
  return CreateVertexInputDescriptor(
    geo,
    base_vertex_offset,
    VertexInternal_t::GetAttributeOffsetMap(buffer_offset),
    VertexInternal_t::GetDefaultAttributeLocationMap()
  );
}

[[nodiscard]]
inline
VertexBufferDescriptors GetPipelineVertexBufferDescriptors(
  Geometry const& geo,
  uint32_t primitive_index = 0u
) {
  return CreatePipelineVertexBufferDescriptors(
    geo, VertexInternal_t::GetDefaultAttributeLocationMap(), primitive_index
  );
}

/* -------------------------------------------------------------------------- */

#endif // AER_RENDERER_RESOURCES_MESH_UTILS_H_