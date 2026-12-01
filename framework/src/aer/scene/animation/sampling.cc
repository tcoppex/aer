#include "aer/scene/animation/sampling.h"

#include <cmath>
#include <algorithm>

/* -------------------------------------------------------------------------- */

namespace scene {

component::Transform BlendTransforms(
  component::Transform const& a,
  component::Transform const& b,
  float t
) {
  component::Transform out{};
  out.translation = lina::lerp(a.translation, b.translation, t);
  out.rotation    = lina::qlerp(a.rotation, b.rotation, t);
  out.scale       = lina::lerp(a.scale, b.scale, t);
  return out;
}

// ----------------------------------------------------------------------------

void BlendPoses(Pose const& a, Pose const& b, float t, Pose& out) {
  if (a.joints.size() != b.joints.size()) {
    LOGE("BlendPoses: joint count mismatch ({} vs {}).", a.joints.size(), b.joints.size());
    return;
  }
  out.joints.resize(a.joints.size());

  for (size_t i = 0; i < a.joints.size(); ++i) {
    out.joints[i] = BlendTransforms(a.joints[i], b.joints[i], t);
  }
}

// ----------------------------------------------------------------------------

void SampleClip(AnimationClip const& clip, float time, bool loop, Pose& out) {
  size_t const sample_count = clip.poses.size();
  if (sample_count == 0u) {
    return;
  }

  // Static pose.
  if (sample_count == 1u || clip.duration <= lina::kTrueEpsilon) {
    out = clip.poses.front();
    return;
  }

  if (loop) {
    time = std::fmod(time, clip.duration);
    if (time < 0.0f) {
      time += clip.duration;
    }
  } else {
    time = std::clamp(time, 0.0f, clip.duration);
  }

  float const position = time * clip.framerate;
  size_t const i0 = std::min(static_cast<size_t>(position), sample_count - 2u);
  float const alpha = std::clamp(position - static_cast<float>(i0), 0.0f, 1.0f);

  BlendPoses(clip.poses[i0], clip.poses[i0 + 1u], alpha, out);
}

// ----------------------------------------------------------------------------

void CollectClipEvents(
  AnimationClip const& clip,
  float from,
  float to,
  bool loop,
  bool include_start,
  std::vector<ClipEventHit>& out
) {
  auto const& events = clip.events;
  float const duration = clip.duration;
  if (events.empty() || (from == to)) {
    return;
  }

  bool const wrap = loop && (duration > lina::kTrueEpsilon);
  if (!wrap) {
    from = std::clamp(from, 0.0f, duration);
    to   = std::clamp(to,   0.0f, duration);
    if (from == to) {
      return;
    }
  }

  bool const reverse = (to < from);
  float const lo = std::min(from, to);
  float const hi = std::max(from, to);

  auto const crossed = [&](float t) {
    return reverse ? (((t < hi) || (include_start && (t == hi))) && (t >= lo))
                   : (((t > lo) || (include_start && (t == lo))) && (t <= hi));
  };
  auto const emit = [&](AnimationEvent const& e, float offset) {
    if (crossed(offset + e.time)) {
      out.push_back({ &clip, &e });
    }
  };

  if (!wrap) {
    if (reverse) {
      for (auto it = events.rbegin(); it != events.rend(); ++it) {
        emit(*it, 0.0f);
      }
    } else {
      for (auto const& e : events) {
        emit(e, 0.0f);
      }
    }
    return;
  }

  constexpr int32_t kMaxPeriods = 8;
  auto k0 = static_cast<int32_t>(std::floor(lo / duration));
  auto k1 = static_cast<int32_t>(std::floor(hi / duration));
  if (k1 - k0 > kMaxPeriods) {
    (reverse ? k1 : k0) = reverse ? (k0 + kMaxPeriods) : (k1 - kMaxPeriods);
  }

  if (reverse) {
    for (int32_t k = k1; k >= k0; --k) {
      for (auto it = events.rbegin(); it != events.rend(); ++it) {
        emit(*it, static_cast<float>(k) * duration);
      }
    }
  } else {
    for (int32_t k = k0; k <= k1; ++k) {
      for (auto const& e : events) {
        emit(e, static_cast<float>(k) * duration);
      }
    }
  }
}

}  // namespace "scene"

/* -------------------------------------------------------------------------- */
