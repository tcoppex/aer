#ifndef AER_SCENE_ANIMATION_SAMPLING_H_
#define AER_SCENE_ANIMATION_SAMPLING_H_

#include <vector>

#include "aer/core/common.h"
#include "aer/scene/animation/skeleton.h"

/* -------------------------------------------------------------------------- */

namespace scene {


[[nodiscard]]
component::Transform BlendTransforms(
  component::Transform const& a,
  component::Transform const& b,
  float t
);

void BlendPoses(Pose const& a, Pose const& b, float t, Pose& out);

void SampleClip(AnimationClip const& clip, float time, bool loop, Pose& out);

void CollectClipEvents(
  AnimationClip const& clip,
  float from,
  float to,
  bool loop,
  bool include_start,
  std::vector<ClipEventHit>& out
);


}  // namespace "scene"

/* -------------------------------------------------------------------------- */

#endif // AER_SCENE_ANIMATION_SAMPLING_H_
