#include "aer/renderer/resources/device_asset.h"

/* -------------------------------------------------------------------------- */

void DeviceAsset::rebaseVertexOffsets(int64_t delta) {
  auto const shift = [delta](uint64_t& v) {
    v += static_cast<uint64_t>(delta);
  };

  shift(buffer_range.vertex.offset);
  for (auto& mesh : meshes) {
    shift(mesh.buffer_range.vertex.offset);
    for (auto& sm : mesh.submeshes) {
      auto& dd = sm.draw_descriptor;
      shift(dd.vertexOffset);
      for (auto& o : dd.vertexInput.vertexBufferOffsets) {
        shift(o);
      }
      if (sm.skin_vertex_offset != kInvalidIndexU64) {
        shift(sm.skin_vertex_offset);
      }
      if (sm.morph_offset != kInvalidIndexU64) {
        shift(sm.morph_offset);
      }
    }
  }
}

// ----------------------------------------------------------------------------

void DeviceAsset::rebaseIndexOffsets(int64_t delta) {
  auto const shift = [delta](uint64_t& v) {
    v += static_cast<uint64_t>(delta);
  };
  shift(buffer_range.index.offset);
  for (auto& mesh : meshes) {
    shift(mesh.buffer_range.index.offset);
    for (auto& sm : mesh.submeshes) {
      shift(sm.draw_descriptor.indexOffset);
    }
  }
}

/* -------------------------------------------------------------------------- */