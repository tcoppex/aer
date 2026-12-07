#ifndef AER_RENDERER_VERTEX_INPUT_H_
#define AER_RENDERER_VERTEX_INPUT_H_

#include "aer/core/common.h"
#include "aer/platform/vulkan/types.h"

#include "aer/scene/geometry.h"
#include "aer/scene/mesh_utils.h"
#include "aer/scene/vertex_layout.h"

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

#endif // AER_RENDERER_VERTEX_INPUT_H_