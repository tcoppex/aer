// ----------------------------------------------------------------------------
/*
  Tonemapping operators.

  Adapted from https://github.com/worleydl/hdr-shaders

  References :
    https://gdcvault.com/play/1012351/Uncharted-2-HDR
    http://slideshare.net/ozlael/hable-john-uncharted2-hdr-lighting
    http://filmicworlds.com/blog/filmic-tonemapping-operators/
    http://filmicworlds.com/blog/why-reinhard-desaturates-your-blacks/
    http://filmicworlds.com/blog/why-a-filmic-curve-saturates-your-blacks/
    http://imdoingitwrong.wordpress.com/2010/08/19/why-reinhard-desaturates-my-blacks-3/
    http://mynameismjp.wordpress.com/2010/04/30/a-closer-look-at-tone-mapping/
    http://renderwonk.com/publications/s2010-color-course/
    https://github.com/KhronosGroup/ToneMapping/
*/
// ----------------------------------------------------------------------------

module tonemapping;


namespace tonemapping {

// ----------------------------------------------------------------------------

public
enum class Mode : int {
  None,
  Linear,
  SimpleReinhard,
  LumaReinhard,
  LumaReinhard2,
  RomBinDaHouse,
  Filmic,
  FilmicACES,
  Uncharted,
  PBRNeutral
}

// ----------------------------------------------------------------------------

float3 gamma_correct(float3 c, float gamma) {
  return pow(c, float3(1.0 / gamma));
}

float luma(float3 c) {
  return dot(c, float3(0.2126, 0.7152, 0.0722));
}

float3 linear_tm(float3 c, float exposure, float gamma) {
  return gamma_correct(saturate(exposure * c), gamma);
}

float3 simple_reinhard(float3 c, float exposure, float gamma) {
  var x = c;
  x *= exposure / (1.0 + x / exposure);
  return gamma_correct(x, gamma);
}

float3 luma_reinhard(float3 c, float gamma) {
  let l = luma(c);
  let x = c * ((l / (1.0 + l)) / max(l, 1e-6));
  return gamma_correct(x, gamma);
}

float3 luma_reinhard_white(float3 c, float gamma) {
  let white = 2.0;
  let l = luma(c);
  let tl = l * (1.0 + l / (white * white)) / (1.0 + l);
  let x = c * (tl / max(l, 1e-6));
  return gamma_correct(x, gamma);
}

float3 rombindahouse(float3 c, float gamma) {
  return gamma_correct(exp(-1.0 / (2.72 * c + 0.15)), gamma);
}

float3 filmic(float3 c) {
  let x = max(float3(0.0), c - 0.004);
  return (x * (6.2 * x + 0.5)) / (x * (6.2 * x + 1.7) + 0.06);
}

float3 filmic_aces(float3 c, float gamma) {
  let x = (c * (2.51 * c + 0.03)) / (c * (2.43 * c + 0.59) + 0.14);
  return gamma_correct(saturate(x), gamma);
}

float3 hable(float3 x) {
  const float A = 0.15; // Shoulder Strength
  const float B = 0.50; // Linear Strength
  const float C = 0.10; // Linear Angle
  const float D = 0.20; // Toe Strength
  const float E = 0.02; // Toe Numerator
  const float F = 0.30; // Toe Denominator
  return ((x * (A * x + C * B) + D * E) / (x * (A * x + B) + D * F)) - E / F;
}

float3 uncharted2(float3 c, float exposure, float gamma) {
  const float W = 11.2; // Linear White Point
  let x = hable(c * exposure) / hable(float3(W));
  return gamma_correct(x, gamma);
}

float3 pbr_neutral(float3 c) {
  let startCompression = 0.8 - 0.04;
  let desaturation = 0.15;

  var x = c;
  let m = min(x.r, min(x.g, x.b));
  let offset = (m < 0.08) ? (m - 6.25 * m * m) : 0.04;
  x -= offset;

  let peak = max(x.r, max(x.g, x.b));
  if (peak < startCompression) {
    return x;
  }

  let d = 1.0 - startCompression;
  let newPeak = 1.0 - d * d / (peak + d - startCompression);
  x *= newPeak / peak;

  let g = 1.0 - 1.0 / (desaturation * (peak - newPeak) + 1.0);
  return lerp(x, float3(newPeak), g);
}

float3 apply(Mode mode, float3 c, float exposure, float gamma) {
  switch (mode) {
    case Mode.Linear:         return linear_tm(c, exposure, gamma);
    case Mode.SimpleReinhard: return simple_reinhard(c, exposure, gamma);
    case Mode.LumaReinhard:   return luma_reinhard(c, gamma);
    case Mode.LumaReinhard2:  return luma_reinhard_white(c, gamma);
    case Mode.RomBinDaHouse:  return rombindahouse(c, gamma);
    case Mode.Filmic:         return filmic(c);
    case Mode.FilmicACES:     return filmic_aces(c, gamma);
    case Mode.Uncharted:      return uncharted2(c, exposure, gamma);
    case Mode.PBRNeutral:     return pbr_neutral(c);
    default:                  return c;
  }
}

// ----------------------------------------------------------------------------

/* Exposure + tonemapping of a linear HDR color, result is *linear* in [0, 1]
 * (the sRGB encoding is done by the swapchain, so no gamma here). */
public float3 to_linear(float3 hdr, float exposure, Mode mode) {
  return apply(mode, hdr * exposure, 1.0, 1.0);
}

// ----------------------------------------------------------------------------

/* Decode an sRGB encoded color to linear, without any tonemapping. */
public float3 srgb_to_linear(float3 srgb) {
  let c = saturate(srgb);
  return select(
    c <= 0.04045,
    c / 12.92,
    pow((c + 0.055) / 1.055, float3(2.4))
  );
}

} // namespace tonemapping