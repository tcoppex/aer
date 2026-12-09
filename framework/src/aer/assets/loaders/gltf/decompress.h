#ifndef AER_ASSETS_PRIVATE_DECOMPRESS_HELPERS_H_
#define AER_ASSETS_PRIVATE_DECOMPRESS_HELPERS_H_

#include "aer/assets/loaders/gltf/cgltf_wrapper.h"

/* -------------------------------------------------------------------------- */

namespace internal::gltf_loader {

// Decodes every EXT_meshopt_compression buffer view.
bool DecompressMeshoptBufferViews(cgltf_data* data);

}

/* -------------------------------------------------------------------------- */

#endif // AER_ASSETS_PRIVATE_DECOMPRESS_HELPERS_H_