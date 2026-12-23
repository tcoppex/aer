#ifndef SHADERS_INTEROP_H_
#define SHADERS_INTEROP_H_

// ---------------------------------------------------------------------------

struct UniformCameraData {
  float4x4 projectionMatrix;
  float4x4 viewMatrix;
};

struct PushConstant {
  float4 uvTransform; // xy: scale, zw: offset (decoder crop)
};

// ---------------------------------------------------------------------------

#endif