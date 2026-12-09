#ifndef AER_WORLD_ANIMATION_SAMPLING_H_
#define AER_WORLD_ANIMATION_SAMPLING_H_

#include <vector>

#include "aer/core/common.h"
#include "aer/world/animation/skeleton.h"

/* -------------------------------------------------------------------------- */

namespace animation {

void BlendPoses(Pose const& a, Pose const& b, float t, Pose& out);

void SampleClip(Clip const& clip, float time, bool loop, Pose& out);

void CollectClipEvents(
  Clip const& clip,
  float from,
  float to,
  bool loop,
  bool include_start,
  std::vector<ClipEventHit>& out
);

} // namespace animation

/* -------------------------------------------------------------------------- */

#endif // AER_WORLD_ANIMATION_SAMPLING_H_
