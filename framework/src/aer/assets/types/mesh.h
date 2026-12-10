#ifndef AER_ASSETS_TYPES_MESH_H_
#define AER_ASSETS_TYPES_MESH_H_

#include <vector>

#include "aer/core/geometry/geometry.h"

namespace assets {

/* -------------------------------------------------------------------------- */

struct Mesh : Geometry {
  // per primitive: index of the material in the owning Asset (file-local)
  std::vector<uint32_t> primitive_materials_index{}; //
};

/* -------------------------------------------------------------------------- */

} // namespace "assets"

#endif // AER_ASSETS_TYPES_MESH_H_
