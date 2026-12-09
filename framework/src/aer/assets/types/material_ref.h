#ifndef AER_ASSETS_TYPES_MATERIAL_REF_H_
#define AER_ASSETS_TYPES_MATERIAL_REF_H_

#include "aer/core/common.h"

namespace assets {

/* -------------------------------------------------------------------------- */

enum class MaterialModel : uint32_t {
  Unknown,
  PBRMetallicRoughness,
  Unlit,
  kCount,
};

// ----------------------------------------------------------------------------

/* Static pipeline states of a material. */
struct MaterialStates {
  bool operator==(MaterialStates const& other) const noexcept {
    return alpha_mode == other.alpha_mode;
  }

  bool operator<(MaterialStates const& other) const noexcept {
    if (*this != other) {
      return alpha_mode < other.alpha_mode;
    }
    return false;
  }

  struct Hasher {
    size_t operator()(MaterialStates const& s) const noexcept {
      return std::hash<int>()(static_cast<int>(s.alpha_mode));
    }
  };

  enum class AlphaMode {
    Opaque,
    Mask,
    Blend,
    kCount
  } alpha_mode{AlphaMode::Opaque};
};

// ----------------------------------------------------------------------------

/* Link a material to its MaterialFx. */
struct MaterialRef {
  // Built-in model id for the material.
  MaterialModel model{}; //

  // Static pipeline states.
  MaterialStates states{};

  // Index to the global resources proxy material.
  uint32_t proxy_index{}; //

  // Index of the material in the MaterialFx internal buffer.
  uint32_t material_index{ kInvalidIndexU32 };
};

/* -------------------------------------------------------------------------- */

} // namespace "assets"

#endif // AER_ASSETS_TYPES_MATERIAL_REF_H_
