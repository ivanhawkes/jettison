// The units light is given in and how much of it the display is shown (docs/rendering.md, "Light units" and
// "Exposure"): a frame is drawn already exposed, each light multiplied by the exposure as it is shaded.
//
// It is written in the subset of GLSL that GLM also compiles as C++, as post.glsl is: no swizzles, no out
// parameters, no struct constructors, float literals with an f suffix.

#ifndef JETTISON_EXPOSURE_GLSL
#define JETTISON_EXPOSURE_GLSL

#include "view.glsl"

// The luminance, in nits, that the display shows as white in a scene that gives no exposure: a glow of it is 1 in
// the frame's own units, and so is a matt white under pi times as many lux. Chosen over the test content, whose
// light it makes a bright interior's; a scene in full sun gives an exposure of its own.
const float kNitsPerWhite = 1000.0f;

// The luminance shown as white at an exposure value of 0, by the sensor's saturation at ISO 100 (ISO 12232, with a
// lens that passes 0.65 of the light: 78 / (100 * 0.65); Lagarde and de Rousiers, "Moving Frostbite to Physically
// Based Rendering", 2014).
const float kWhiteAtZero = 1.2f;

// The luminance a reflected light meter gives an exposure value of 0 for, at ISO 100 (ISO 2720, K = 12.5): what it
// measures is shown at about a tenth of white.
const float kMeteredAtZero = 0.125f;

// How fast the exposure closes on what is metered, a second, as the share left falls by e: towards brighter light
// sooner than towards darker, as eyes do.
const float kAdaptToBright = 3.0f;
const float kAdaptToDark = 1.0f;

// The metering's bins, evenly over these powers of two of a nit. What is darker than the least is black, which
// tells nothing of the light, and is left out.
const uint kMeterBins = 256u;
const float kLeastMeteredPower = -10.0f;
const float kMostMeteredPower = 22.0f;

// Every so many pixels across and down are metered.
const uint kMeterStride = 2u;

// The shares of what is metered, from the darkest and the brightest, that are left out. What is dark is most of a
// view of space, or of a cabin about its windscreen, and is not what is looked at; a lamp or the sun is little of
// any view.
const float kDarkestLeftOut = 0.7f;
const float kBrightestLeftOut = 0.02f;

// How many times a pixel at the view's middle counts one at its corners, and how fast that falls off.
const float kMiddleWeight = 8.0f;
const float kMiddleFalloff = 2.5f;

// What light is multiplied by at an exposure value (EV at ISO 100), in whites a nit.
float ExposureOf(float value)
{
	return 1.0f / (kWhiteAtZero * exp2(value));
}

// The exposure value a meter gives for a luminance, as a power of two of a nit.
float MeteredValue(float power)
{
	return power - log2(kMeteredAtZero);
}

uint MeterBin(float nits)
{
	float share = (log2(nits) - kLeastMeteredPower) / (kMostMeteredPower - kLeastMeteredPower);
	return uint(clamp(share, 0.0f, 1.0f) * (float(kMeterBins) - 0.5f));
}

// The middle of a bin, as a power of two of a nit.
float MeterBinPower(uint bin)
{
	return mix(kLeastMeteredPower, kMostMeteredPower, (float(bin) + 0.5f) / float(kMeterBins));
}

// What a pixel counts for, by where it is on the screen, from 0 to 1 across and down.
uint MeterWeight(vec2 at)
{
	vec2 off = at * 2.0f - 1.0f;
	return uint(1.0f + (kMiddleWeight - 1.0f) * exp(-kMiddleFalloff * dot(off, off)) + 0.5f);
}

// How much of a bin is metered, given what the darker bins hold and all of them.
float MeteredShare(float darker, float held, float total)
{
	float from = max(darker, total * kDarkestLeftOut);
	float to = min(darker + held, total * (1.0f - kBrightestLeftOut));
	return max(to - from, 0.0f);
}

// The exposure value some seconds on, on its way to another: nearer it, and never past it.
float AdaptedValue(float value, float towards, float seconds)
{
	float speed = towards > value ? kAdaptToBright : kAdaptToDark;
	return towards + (value - towards) * exp(-speed * seconds);
}

#endif
