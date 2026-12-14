#include "aer/renderer/lighting/light_manager.h"

#include <algorithm>
#include <cmath>

#include "aer/core/utils.h"
#include "aer/world/ecs/light_components.h"
#include "aer/renderer/render_context.h"

/* -------------------------------------------------------------------------- */

namespace {

using lighting_shader_interop::LightData;
static_assert(sizeof(LightData) == 64u, "LightData must match the shader layout.");

using lighting_shader_interop::LightingData;
static_assert(sizeof(LightingData) == 40u, "LightingData must match the shader layout.");

using LightType = assets::LightType;
static_assert(static_cast<uint32_t>(LightType::Directional) == LIGHT_TYPE_DIRECTIONAL);
static_assert(static_cast<uint32_t>(LightType::Point)       == LIGHT_TYPE_POINT);
static_assert(static_cast<uint32_t>(LightType::Spot)        == LIGHT_TYPE_SPOT);

using ecs::component::Light; //

// Illuminance below which a light is considered to have no influence, used to
// derive the range of lights that do not specify one.
constexpr float kAutoRangeCutoff = 0.01f;

// ----------------------------------------------------------------------------

LightData ToShaderLight(Light const& light, mat4 const& world) {
  float const i = light.intensity;
  vec3 const intensity(light.color.x * i, light.color.y * i, light.color.z * i);

  float range = light.range;
  if ((light.type != LightType::Directional) && (range <= 0.0f)) {
    float const peak = std::max({intensity.x, intensity.y, intensity.z});
    range = std::sqrt(std::max(peak, 0.0f) / kAutoRangeCutoff);
  }

  // Spot cone : saturate(cos * scale + offset)^2
  float spot_scale = 0.0f;
  float spot_offset = 1.0f;
  if (light.type == LightType::Spot) {
    float const cos_outer = std::cos(light.outer_cone);
    float const cos_inner = std::cos(light.inner_cone);
    spot_scale  = 1.0f / std::max(cos_inner - cos_outer, 1e-4f);
    spot_offset = -cos_outer * spot_scale;
  }

  return {
    .position     = lina::to_vec3(world.w),
    .range        = range,
    .intensity    = intensity,
    .type         = static_cast<uint32_t>(light.type),
    .direction    = -lina::normalize(lina::to_vec3(world.z)),   // (local -Z)
    .spot_scale   = spot_scale,
    .spot_offset  = spot_offset,
    .shadow_index = -1,
  };
}

// Same sun as the one that used to be hardcoded in the shader.
LightData MakeFallbackSun() {
  return {
    .intensity    = vec3(1.0f, 1.0f, 1.0f),
    .type         = LIGHT_TYPE_DIRECTIONAL,
    .direction    = -lina::normalize(vec3(-5.0f, 10.0f, 10.0f)),
    .shadow_index = -1,
  };
}

} // namespace

/* -------------------------------------------------------------------------- */

bool LightManager::setup(RenderContext const& context, uint32_t frames_in_flight) {
  context_ptr_ = &context;

  technique_ = std::make_shared<BruteForceLighting>();
  if (!technique_->setup(context, frames_in_flight)) {
    LOGE("LightManager: failed to setup the \"{}\" technique.", technique_->name());
    return false;
  }

  slice_stride_ = utils::AlignTo(
    kHeaderSize + kMaxLights * sizeof(LightData),
    kSliceAlignment
  );

  buffer_ = context_ptr_->createBuffer(
    slice_stride_ * frames_in_flight,
    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT
  | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT
    ,
    VMA_MEMORY_USAGE_AUTO,
    VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT
  | VMA_ALLOCATION_CREATE_MAPPED_BIT
  );
  if (!buffer_.valid()) {
    LOGE("LightManager: failed to allocate the lights ring buffer.");
    return false;
  }

  return true;
}

// ----------------------------------------------------------------------------

void LightManager::release() {
  if (context_ptr_ == nullptr) {
    return;
  }
  if (technique_) {
    technique_->release();
    technique_.reset();
  }
  context_ptr_->destroyBuffer(buffer_);
  *this = {};
}

// ----------------------------------------------------------------------------

void LightManager::update(ecs::Hierarchy& scene) {
  using namespace ecs::component;

  directionals_.clear();
  positionals_.clear();

  scene.each<GlobalTransform, Light>(
    [&](GlobalTransform const& global, Light const& light) {
      if (!light.enabled) {
        return;
      }
      auto& dst = (light.type == LightType::Directional) ? directionals_ : positionals_;
      dst.push_back(ToShaderLight(light, global.worldMatrix));
    }
  );

  if (directionals_.empty() && fallback_sun_enabled_) {
    directionals_.push_back(MakeFallbackSun());
  }

  // Bound the total, directional lights have priority.
  size_t const dir_count = std::min<size_t>(directionals_.size(), kMaxLights);
  size_t const pos_count = std::min<size_t>(positionals_.size(), kMaxLights - dir_count);
  if (((dir_count + pos_count) < (directionals_.size() + positionals_.size()))
   && !overflow_warned_) {
    LOGW("LightManager: more than {} lights, the extra ones are ignored.", kMaxLights);
    overflow_warned_ = true;
  }

  // Directional lights first (cf. LightingData::directional_count).
  lights_.clear();
  lights_.insert(lights_.end(), directionals_.begin(), directionals_.begin() + dir_count);
  lights_.insert(lights_.end(), positionals_.begin(), positionals_.begin() + pos_count);
  directional_count_ = static_cast<uint32_t>(dir_count);
}

// ----------------------------------------------------------------------------

void LightManager::upload(uint32_t ring_slot) {
  VkDeviceSize const offset = static_cast<VkDeviceSize>(ring_slot) * slice_stride_;
  VkDeviceAddress const base = buffer_.address + offset;

  LightingData header{
    .lights_address    = base + kHeaderSize,
    .light_count       = static_cast<uint32_t>(lights_.size()),
    .directional_count = directional_count_,
    .technique         = technique_->id(),
  };
  technique_->fillLightingData(header, ring_slot);

  context_ptr_->writeBuffer(buffer_, offset, &header, 0u, sizeof(header));
  if (!lights_.empty()) {
    context_ptr_->writeBuffer(
      buffer_,
      offset + kHeaderSize,
      lights_.data(),
      0u,
      lights_.size() * sizeof(LightData)
    );
  }

  address_ = base;
}

/* -------------------------------------------------------------------------- */