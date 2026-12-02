// A model drawn for the first time after its scene is shown fades in from nothing to whole
// (docs/rendering.md, "Fading in what loads late"): an opaque draw leaves out a share of its pixels,
// by a pattern fixed on the screen, rather than blending, so it needs no sorting and its depth stays
// right. The depth prepass and the opaque programs leave out the same pixels, since the opaque pass
// tests its depth against the prepass's for equality.

#ifndef JETTISON_FADE_IN_GLSL
#define JETTISON_FADE_IN_GLSL

// Interleaved gradient noise (Jimenez, "Next Generation Post Processing in Call of Duty: Advanced
// Warfare", 2014): a value in [0, 1) at each pixel, its neighbours spread evenly through the range, so
// any share of a surface is left out evenly. A function of the pixel alone, the same in every pass.
float FadeInNoise(vec2 pixel)
{
	return fract(52.9829189 * fract(dot(floor(pixel), vec2(0.06711056, 0.00583715))));
}

// Whether this fragment of a draw faded in this far is left out: none at 1, every one at 0.
bool FadedOut(float fadeIn)
{
	return fadeIn < 1.0 && FadeInNoise(gl_FragCoord.xy) >= fadeIn;
}

#endif
