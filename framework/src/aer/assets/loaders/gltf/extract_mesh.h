#ifndef AER_ASSETS_PRIVATE_EXTRACT_MESH_HELPERS_H_
#define AER_ASSETS_PRIVATE_EXTRACT_MESH_HELPERS_H_

#include <vector>

#include "aer/assets/loaders/gltf/cgltf_wrapper.h"

#include "aer/core/math/math.h"
#include "aer/core/geometry/geometry.h"
#include "aer/assets/types/mesh.h"

#include "aer/shaders/vertex_layout.h"
#include "aer/shaders/skinning_layout.h"

/* -------------------------------------------------------------------------- */

bool IsPrimitiveSupported(cgltf_primitive const& prim, bool restructure);

// ----------------------------------------------------------------------------

// Appends the primitive's (non-Draco) indices to the mesh.
// Returns false, WITHOUT touching the mesh, if the format is unsupported.
bool AppendPrimitiveIndices(
  cgltf_primitive const& prim,
  bool force32,
  assets::Mesh& mesh,
  Geometry::Primitive& primitive
);

// ----------------------------------------------------------------------------

// Convert primitive attributes to VertexLayout + SkinVertex.
bool AppendPrimitiveRestructured(
  cgltf_primitive const& prim,
  bool force32,
  std::vector<VertexLayout>& vertices,   // scratch
  std::vector<SkinningLayout>& skin_vertices, // scratch
  assets::Mesh& mesh,
  Geometry::Primitive& primitive
);

// ----------------------------------------------------------------------------

// Primitive attributes are copied as is, the layout of the first primitive is shared.
bool AppendPrimitiveRaw(
  cgltf_primitive const& prim,
  assets::Mesh& mesh,
  Geometry::Primitive& primitive
);

/* -------------------------------------------------------------------------- */

#endif // AER_ASSETS_PRIVATE_EXTRACT_MESH_HELPERS_H_