#ifndef AER_ASSETS_TYPES_CLIP_H_
#define AER_ASSETS_TYPES_CLIP_H_

#include <algorithm> //
#include <string>
#include <string_view>
#include <vector>

#include "aer/core/common.h"
#include "aer/core/math/transform.h"

/* -------------------------------------------------------------------------- */

namespace assets {

template<typename T>
using JointBuffer = std::vector<T>;

struct Pose {
  JointBuffer<Transform> joints{};
};

// ----------------------------------------------------------------------------

struct ClipEvent {
  std::string name{};
  float time{};
  float value{};
};

// ----------------------------------------------------------------------------

struct Clip {
  std::string name{};
  float duration{};   // seconds
  float framerate{};  // samples per second
  std::vector<Pose> poses{};
  std::vector<ClipEvent> events{};

  void setup(
    std::string_view clip_name,
    uint32_t sampleCount,
    float clip_duration,
    uint32_t jointCount
  ) {
    name = std::string(clip_name);
    duration = clip_duration;
    framerate = (sampleCount > 1u)
              ? static_cast<float>(sampleCount - 1u) / lina::max(duration, lina::kTrueEpsilon)
              : 0.0f;

    poses.resize(sampleCount);
    for (auto& pose : poses) {
      pose.joints.resize(jointCount);
    }
  }

  void addEvent(float time, std::string_view event_name, float value = 0.0f) {
    time = std::clamp(time, 0.0f, duration);
    auto const it = std::ranges::upper_bound(events, time, {}, &ClipEvent::time);
    events.insert(it, ClipEvent{
      .name = std::string(event_name),
      .time = time,
      .value = value,
    });
  }
};

// ----------------------------------------------------------------------------

struct ClipEventHit {
  Clip const* clip{};
  ClipEvent const* event{};
};

} // namespace "assets"

/* -------------------------------------------------------------------------- */

#endif // AER_ASSETS_TYPES_CLIP_H_
