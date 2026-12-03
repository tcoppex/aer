#ifndef AER_SCENE_PRIVATE_DECOMPRESS_HELPERS_H_
#define AER_SCENE_PRIVATE_DECOMPRESS_HELPERS_H_

#include "aer/scene/private/cgltf_wrapper.h"

/* -------------------------------------------------------------------------- */

namespace internal::gltf_loader {

// Decodes every EXT_meshopt_compression buffer view.
bool DecompressMeshoptBufferViews(cgltf_data* data);

}

/* -------------------------------------------------------------------------- */

#endif // AER_SCENE_PRIVATE_DECOMPRESS_HELPERS_H_