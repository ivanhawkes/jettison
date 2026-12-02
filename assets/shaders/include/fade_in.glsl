// A model drawn for the first time after its scene is shown fades in from nothing to whole, and a
// level of detail it changes to cross-fades from the last (docs/rendering.md, "Fading in what loads
// late"): an opaque draw leaves out a share of its pixels, by a pattern fixed on the screen, rather
// than blending, so it needs no sorting and its depth stays right. The depth prepass and the opaque
// programs leave out the same pixels, since the opaque pass draws only at the prepass's depth or
// nearer.

#ifndef JETTISON_FADE_IN_GLSL
#define JETTISON_FADE_IN_GLSL

// The R2 sequence's lattice on the pixel (Roberts, "The Unreasonable Effectiveness of Quasirandom
// Sequences", 2018): a value in [0, 1) at each pixel, its neighbours spread evenly through the range,
// so any share of a surface is left out evenly. In 32-bit fixed point, wrapping, so every pipeline
// gives a pixel the same value to the bit: float arithmetic may be contracted differently in each,
// which would put a pixel the prepass keeps on the other side of the threshold in the opaque pass.
// The steps are 2^32 over the plastic number and over its square.
const uint kFadeInStepX = 3242174889u;
const uint kFadeInStepY = 2447445414u;
const float kFadeInUnit = 1.0 / 16777216.0;

float FadeInNoise(uvec2 pixel)
{
	return float((pixel.x * kFadeInStepX + pixel.y * kFadeInStepY) >> 8u) * kFadeInUnit;
}

// Whether this fragment of a draw that draws the dither's values from fade.x to fade.y is left out:
// none from 0 to 1. Two draws given ranges that meet, as a level and the one it changes from are,
// draw each pixel once between them. The pixel's centre is a half past its integer, which a float
// holds exactly, so its conversion is exact.
bool FadedOut(vec2 fade)
{
	if (fade.x <= 0.0 && fade.y >= 1.0)
		return false;
	float noise = FadeInNoise(uvec2(gl_FragCoord.xy));
	return noise < fade.x || noise >= fade.y;
}

#endif
