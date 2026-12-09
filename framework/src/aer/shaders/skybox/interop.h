#ifndef AER_SHADERS_SKYBOX_INTEROP_H_
#define AER_SHADERS_SKYBOX_INTEROP_H_

#if !defined(STATIC_CONST)

#if defined(_GLSL_)
#define STATIC_CONST const
#define float4x4  mat4
#else
#define STATIC_CONST static const
#endif

#endif

// ----------------------------------------------------------------------------

STATIC_CONST uint kAttribLocation_Position = 0;
STATIC_CONST uint kAttribLocation_Normal   = 1;
STATIC_CONST uint kAttribLocation_Texcoord = 2;

// ----------------------------------------------------------------------------

STATIC_CONST uint kDescriptorSetBinding_Skybox_Sampler = 0;

// ----------------------------------------------------------------------------

STATIC_CONST uint kDescriptorSetBinding_IntegrateBRDF_StorageImage = 2; //

STATIC_CONST uint kCompute_IntegrateBRDF_kernelSize_x = 32u; //
STATIC_CONST uint kCompute_IntegrateBRDF_kernelSize_y = 32u; //

// ----------------------------------------------------------------------------

// ----------------------------
// Technically we would need 2 MVPs for stereoscopical device, but it might
// outgrows a lower pushconstant limits (144 bytes < 128 bytes).
// So either we remove some bytes or we have to push a buffer descriptor.
// struct CameraData {
//   mat4 mvpMatrix[2];
// };
// ----------------------------

// 88 bytes < 128 bytes
struct PushConstant {
  // (skybox)
  float4x4 mvpMatrix[1]; //
  float hdrIntensity;   // background only brightness scale.
  float exposure;       // linear exposure scale (2^EV), applied before tonemapping.
  uint tonemapping;     // TONEMAPPING_* (cf. shared/tonemapping.glsl).
  // -----
  // (integrated BRDF)
  uint mapResolution;
  uint numSamples;
  uint numElements;
};

#if defined(_GLSL_)
#define GetModelViewProjMatrix() pushConstant.mvpMatrix[0*gl_ViewIndex]
#endif

// ----------------------------------------------------------------------------

#endif