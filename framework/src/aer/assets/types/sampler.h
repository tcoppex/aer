#ifndef AER_ASSETS_TYPES_SAMPLER_H_
#define AER_ASSETS_TYPES_SAMPLER_H_

#include "aer/backend/vulkan_wrapper.h" // for VkSamplerCreateInfo..

namespace assets {

/* -------------------------------------------------------------------------- */

struct Sampler {
  Sampler() = default;

  Sampler(VkSamplerCreateInfo _info)
    : info(_info)
    , set_(true)
  {}

  bool use_default() const {
    return !set_;
  }

  // (might be changed to not use Vulkan internally)
  VkSamplerCreateInfo info{}; //

 private:
  bool set_{};
};

/* -------------------------------------------------------------------------- */

}  // namespace assets

#endif // AER_ASSETS_TYPES_SAMPLER_H_
