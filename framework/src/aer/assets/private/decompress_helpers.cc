#include "aer/assets/private/decompress_helpers.h"

#include <meshoptimizer.h>

#include "aer/core/logger.h"

/* -------------------------------------------------------------------------- */

namespace internal::gltf_loader {

namespace {

bool IsMeshoptViewValid(cgltf_buffer_view const& view) {
  auto const& mc = view.meshopt_compression;

  if (!mc.buffer || !mc.buffer->data) {
    LOGE("[GLTF] meshopt: compressed buffer is not loaded.");
    return false;
  }
  if (mc.offset > mc.buffer->size || mc.size > mc.buffer->size - mc.offset) {
    LOGE("[GLTF] meshopt: compressed range is out of its buffer.");
    return false;
  }
  if (mc.count == 0u || mc.stride == 0u || mc.count * mc.stride != view.size) {
    LOGE("[GLTF] meshopt: decoded size does not match the buffer view.");
    return false;
  }

  switch (mc.mode) {
    case cgltf_meshopt_compression_mode_attributes:
      if (mc.stride > 256u || (mc.stride % 4u) != 0u) {
        LOGE("[GLTF] meshopt: invalid attributes stride {}.", uint32_t(mc.stride));
        return false;
      }
    break;

    case cgltf_meshopt_compression_mode_triangles:
      if ((mc.count % 3u) != 0u) {
        LOGE("[GLTF] meshopt: triangles count is not a multiple of 3.");
        return false;
      }
      [[fallthrough]];
    case cgltf_meshopt_compression_mode_indices:
      if ((mc.stride != 2u && mc.stride != 4u)
       || (mc.filter != cgltf_meshopt_compression_filter_none)) {
        LOGE("[GLTF] meshopt: invalid indices stride or filter.");
        return false;
      }
    break;

    default:
      LOGE("[GLTF] meshopt: invalid compression mode.");
      return false;
  }

  if ( (mc.filter == cgltf_meshopt_compression_filter_octahedral
        && mc.stride != 4u && mc.stride != 8u)
    || (mc.filter == cgltf_meshopt_compression_filter_quaternion
        && mc.stride != 8u)) {
    LOGE("[GLTF] meshopt: invalid stride for the filter.");
    return false;
  }
  return true;
}

bool DecodeMeshoptBufferView(cgltf_data* data, cgltf_buffer_view& view) {
  if (!IsMeshoptViewValid(view)) {
    return false;
  }
  auto const& mc = view.meshopt_compression;

  auto* dst = static_cast<unsigned char*>(
    data->memory.alloc_func(data->memory.user_data, view.size)
  );
  if (!dst) {
    return false;
  }
  auto const* src = static_cast<unsigned char const*>(mc.buffer->data) + mc.offset;

  int err = -1;
  switch (mc.mode) {
    case cgltf_meshopt_compression_mode_attributes:
      err = meshopt_decodeVertexBuffer(dst, mc.count, mc.stride, src, mc.size);
    break;

    case cgltf_meshopt_compression_mode_triangles:
      err = meshopt_decodeIndexBuffer(dst, mc.count, mc.stride, src, mc.size);
    break;

    case cgltf_meshopt_compression_mode_indices:
      err = meshopt_decodeIndexSequence(dst, mc.count, mc.stride, src, mc.size);
    break;

    default:
    break;
  }

  if (err != 0) {
    data->memory.free_func(data->memory.user_data, dst);
    return false;
  }

  switch (mc.filter) {
    case cgltf_meshopt_compression_filter_octahedral:
      meshopt_decodeFilterOct(dst, mc.count, mc.stride);
    break;

    case cgltf_meshopt_compression_filter_quaternion:
      meshopt_decodeFilterQuat(dst, mc.count, mc.stride);
    break;

    case cgltf_meshopt_compression_filter_exponential:
      meshopt_decodeFilterExp(dst, mc.count, mc.stride);
    break;

    default:
    break;
  }

  view.data = dst;
  return true;
}

} // namespace ""

/* -------------------------------------------------------------------------- */

bool DecompressMeshoptBufferViews(cgltf_data* data) {
  uint32_t decoded_count = 0u;

  for (cgltf_size i = 0; i < data->buffer_views_count; ++i) {
    auto& view = data->buffer_views[i];
    if (!view.has_meshopt_compression || view.data) {
      continue;
    }
    if (!DecodeMeshoptBufferView(data, view)) {
      LOGE("[GLTF] meshopt: failed to decode buffer view {}.", uint32_t(i));
      return false;
    }
    ++decoded_count;
  }

  if (decoded_count > 0u) {
    LOGD("[GLTF] {} meshopt buffer view(s) decoded.", decoded_count);
  }
  return true;
}

} // namespace internal::gltf_loader"

/* -------------------------------------------------------------------------- */