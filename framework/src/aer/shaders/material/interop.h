#ifndef AER_SHADERS_MATERIAL_INTEROP_H_
#define AER_SHADERS_MATERIAL_INTEROP_H_

// (don't include here to avoid conflict in host namespace)
// #include "material/renderer_flags.h"

// ----------------------------------------------------------------------------

#if defined(_GLSL_)

#extension GL_EXT_scalar_block_layout : require
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_buffer_reference2 : require
#extension GL_EXT_shader_explicit_arithmetic_types : require
#extension GL_EXT_multiview : require

#elif defined(__SLANG__)

typealias mat4 = float4x4;
typealias mat4x3 = float4x3;
typealias vec4 = float4;
typealias vec3 = float3;
typealias vec2 = float2;

#endif

// ----------------------------------------------------------------------------

#if !defined(STATIC_CONST)
#if defined(_GLSL_)
#define STATIC_CONST const
#else
#define STATIC_CONST static const
#endif
#endif

#if !defined(SLANG_PUBLIC)
#if defined(__SLANG__)
#define SLANG_PUBLIC public
#else
#define SLANG_PUBLIC
#endif
#endif

// ----------------------------------------------------------------------------
// -- Macro helpers --

#if defined(_GLSL_)

#define GetCameraData(frameData, viewIndex) \
  frameData.cameras[viewIndex]

#define GetTexture(texture_id) \
  uTextureChannels[nonuniformEXT(texture_id)]

#elif defined(__SLANG__)

#define GetCameraData(frameData, viewIndex) \
  frameData.cameras[viewIndex]

#define GetTexture(texture_id) \
  uTextureChannels[NonUniformResourceIndex(texture_id)]

#endif

// ----------------------------------------------------------------------------
// -- Vertex Inputs --

STATIC_CONST uint kAttribLocation_Position = 0;
STATIC_CONST uint kAttribLocation_Normal   = 1;
STATIC_CONST uint kAttribLocation_Texcoord = 2;
STATIC_CONST uint kAttribLocation_Tangent  = 3;

SLANG_PUBLIC
struct Vertex {
  SLANG_PUBLIC vec3 position; float _pad0[1];
  SLANG_PUBLIC vec3 normal;   float _pad1[1];
  SLANG_PUBLIC vec4 tangent;
  SLANG_PUBLIC vec2 texcoord; float _pad2[2];
};

// ----------------------------------------------------------------------------
// -- Ray Tracing --

SLANG_PUBLIC
struct RTGeometryData {
  SLANG_PUBLIC uint64_t vertex_address;    // first vertex of the submesh (Vertex layout)
  SLANG_PUBLIC uint64_t index_address;     // first index of the submesh
  SLANG_PUBLIC uint64_t material_address;  // fx material buffer, 0 = no material
  SLANG_PUBLIC uint     material_index;    // slot in that buffer
  SLANG_PUBLIC uint     index_is_u16;      // 1: 16 bit indices, 0: 32 bit
};

// ----------------------------------------------------------------------------
// -- Descriptor Sets --

// set index as used for MaterialFx and bindings as defined in descriptor_registry.

STATIC_CONST uint kDescriptorSet_Internal = 0; // (might be unused)

STATIC_CONST uint kDescriptorSet_Scene = 1;
STATIC_CONST uint kDescriptorSet_Scene_IBL_Prefiltered     = 0;
STATIC_CONST uint kDescriptorSet_Scene_IBL_Irradiance      = 1;
STATIC_CONST uint kDescriptorSet_Scene_IBL_SpecularBRDF    = 2;
STATIC_CONST uint kDescriptorSet_Scene_Textures            = 3; // (must be last to use variable count)

STATIC_CONST uint kDescriptorSet_RayTracing = 2;
STATIC_CONST uint kDescriptorSet_RayTracing_TLAS           = 0;

// ----------------------------------------------------------------------------
// -- Utility structs & constants --

// [hacky] the order *must* match the Camera::Matrices struct.
struct CameraData {
  mat4 projectionMatrix;
  mat4 invProjectionMatrix;
  mat4 viewMatrix;
  mat4 invViewMatrix;
  mat4 viewProjMatrix;
};

// ----------------------------------------------------------------------------
// -- Uniform Buffer(s) --

struct FrameData {
  CameraData cameras[2];
  mat4 default_world_matrix;
  vec4 cameraPos_Time;   // xxx
  vec2 resolution;
  uint frame;
  uint renderer_states; // (wip) (cf. renderer_flags.h)
  float exposure;       // linear exposure scale (2^EV), applied before tonemapping.
  uint tonemapping;     // TONEMAPPING_* (cf. shared/tonemapping.glsl).
  uint64_t lighting_address;  // LightingData (cf. shared/lighting/interop.h), keep 8-bytes aligned.
  float near_fade_min;  // distance under which geometry is fully dithered out.
  float near_fade_max;  // distance above which it is fully visible (<= 0 : disabled).
};

// ----------------------------------------------------------------------------
// -- Storage Buffer(s) --

struct TransformData {
  mat4 worldMatrix;
};

// ----------------------------------------------------------------------------

#endif // AER_SHADERS_MATERIAL_INTEROP_H_
