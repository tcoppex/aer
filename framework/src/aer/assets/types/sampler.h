#ifndef AER_ASSETS_TYPES_SAMPLER_H_
#define AER_ASSETS_TYPES_SAMPLER_H_

#include <cstdint>

namespace assets {

/* -------------------------------------------------------------------------- */

enum class FilterMode : uint8_t {
  Nearest,
  Linear
};

enum class MipmapMode : uint8_t {
  None,
  Nearest,
  Linear
};

enum class AddressMode : uint8_t {
  Repeat,
  MirroredRepeat,
  ClampToEdge
};

struct Sampler {
  FilterMode mag{FilterMode::Linear};
  FilterMode min{FilterMode::Linear};
  MipmapMode mipmap{MipmapMode::Linear};
  AddressMode wrap_u{AddressMode::Repeat};
  AddressMode wrap_v{AddressMode::Repeat};
  bool custom{};

  constexpr bool use_default() const noexcept {
    return !custom;
  }
};

/* -------------------------------------------------------------------------- */

}  // namespace "assets"

#endif // AER_ASSETS_TYPES_SAMPLER_H_
