#ifndef AER_WORLD_ANIMATION_SAMPLING_H_
#define AER_WORLD_ANIMATION_SAMPLING_H_

#include <vector>

#include "aer/core/common.h"
#include "aer/assets/types/clip.h"

/* -------------------------------------------------------------------------- */

namespace animation {

void BlendPoses(assets::Pose const& a, assets::Pose const& b, float t, assets::Pose& out);

void SampleClip(assets::Clip const& clip, float time, bool loop, assets::Pose& out);

void CollectClipEvents(
  assets::Clip const& clip,
  float from,
  float to,
  bool loop,
  bool include_start,
  std::vector<assets::ClipEventHit>& out
);

} // namespace animation

/* -------------------------------------------------------------------------- */

#endif // AER_WORLD_ANIMATION_SAMPLING_H_
