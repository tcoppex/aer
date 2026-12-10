#include "aer/renderer/resources/sampler_pool.h"
#include "aer/backend/utils.h"

/* ---------------------------------------------------------------------------*/

namespace {

constexpr VkFilter toVk(assets::FilterMode mode) noexcept {
  switch (mode) {
    case assets::FilterMode::Nearest: return VK_FILTER_NEAREST;
    case assets::FilterMode::Linear:  return VK_FILTER_LINEAR;
  }
  return VK_FILTER_LINEAR;
}

constexpr VkSamplerMipmapMode toVk(assets::MipmapMode mode) noexcept {
  switch (mode) {
    case assets::MipmapMode::None:
    case assets::MipmapMode::Nearest: return VK_SAMPLER_MIPMAP_MODE_NEAREST;
    case assets::MipmapMode::Linear:  return VK_SAMPLER_MIPMAP_MODE_LINEAR;
  }
  return VK_SAMPLER_MIPMAP_MODE_LINEAR;
}

constexpr VkSamplerAddressMode toVk(assets::AddressMode mode) noexcept {
  switch (mode) {
    case assets::AddressMode::Repeat:         return VK_SAMPLER_ADDRESS_MODE_REPEAT;
    case assets::AddressMode::MirroredRepeat: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    case assets::AddressMode::ClampToEdge:    return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  }
  return VK_SAMPLER_ADDRESS_MODE_REPEAT;
}

}

/* ---------------------------------------------------------------------------*/

VkSampler SamplerPool::get(VkSamplerCreateInfo info) const {
  info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
  if (auto it = map_.find(info); it != map_.end()) {
    return it->second;
  }
  VkSampler sampler = createSampler(info);
  map_[info] = sampler;
  return sampler;
}

// -----------------------------------------------------------------------------

VkSampler SamplerPool::convert(assets::Sampler const& s) const {
  if (s.use_default()) {
    return default_sampler();
  }
  bool const mips = (s.mipmap != assets::MipmapMode::None);
  return get({
    .magFilter        = toVk(s.mag),
    .minFilter        = toVk(s.min),
    .mipmapMode       = toVk(s.mipmap),
    .addressModeU     = toVk(s.wrap_u),
    .addressModeV     = toVk(s.wrap_v),
    .addressModeW     = toVk(s.wrap_u),
    // ---------------------------
    .anisotropyEnable = VK_TRUE,
    .maxAnisotropy    = 16.0f,
    // ---------------------------
    .maxLod           = mips ? VK_LOD_CLAMP_NONE : 0.25f,
  });
}

// -----------------------------------------------------------------------------

VkSampler SamplerPool::createSampler(VkSamplerCreateInfo info) const {
  LOG_CHECK( device_ != VK_NULL_HANDLE );
  VkSampler sampler{};
  info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
  CHECK_VK( vkCreateSampler(device_, &info, nullptr, &sampler) );
  return sampler;
}

// -----------------------------------------------------------------------------

void SamplerPool::destroy(VkSampler sampler) {
  for (auto it = map_.begin(); it != map_.end(); ) {
    if (it->second == sampler) {
      vkDestroySampler(device_, it->second, nullptr);
      it = map_.erase(it);
    } else {
      ++it;
    }
  }
}

/* ---------------------------------------------------------------------------*/