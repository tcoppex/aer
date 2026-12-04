#ifndef SHADERS_SHARED_DITHER_GLSL_
#define SHADERS_SHARED_DITHER_GLSL_

/* -------------------------------------------------------------------------- */

// Bayer matrix threshold in ]0, 1[ for a pixel coordinate.
// (computed by bit interleaving of (x ^ y) and y, no lookup table)

float bayer8x8(uvec2 pixel) {
  pixel &= 7u;
  const uint a = pixel.x ^ pixel.y;
  const uint y = pixel.y;
  const uint v = ((a & 1u) << 5u) | ((y & 1u) << 4u)
               | ((a & 2u) << 2u) | ((y & 2u) << 1u)
               | ((a & 4u) >> 1u) | ((y & 4u) >> 2u);
  return (float(v) + 0.5) / 64.0;
}

float bayer16x16(uvec2 pixel) {
  pixel &= 15u;
  const uint a = pixel.x ^ pixel.y;
  const uint y = pixel.y;
  const uint v = ((a & 1u) << 7u) | ((y & 1u) << 6u)
               | ((a & 2u) << 4u) | ((y & 2u) << 3u)
               | ((a & 4u) << 1u) | (y & 4u)
               | ((a & 8u) >> 2u) | ((y & 8u) >> 3u);
  return (float(v) + 0.5) / 256.0;
}

// ----------------------------------------------------------------------------

// Screen-door transparency : true when the fragment must be dropped.
bool screen_door_discard(float visibility, vec2 fragCoord) {
  return visibility <= bayer16x16(uvec2(fragCoord));
}

/* -------------------------------------------------------------------------- */

#endif // SHADERS_SHARED_DITHER_GLSL_