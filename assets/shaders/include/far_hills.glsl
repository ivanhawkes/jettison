// The shadows of far hills (docs/rendering.md, "Shadows of far hills"): past where rays or the cascades
// reach, how much of the sun gets by the hills to a place, from the height the ground's shadow reaches there and
// how far off the hill is that throws it (Render::FarHills). It is written in the subset of GLSL that GLM also
// compiles as C++, as shadows.glsl is.

#ifndef JETTISON_FAR_HILLS_GLSL
#define JETTISON_FAR_HILLS_GLSL

// The shares of the sun's other shadows' reach between which these come in: whole where those begin to fade
// (kShadowBlendBand), so that over the change a place has both, which agree, and no line of light shows.
const float kFarHillsFrom = 0.8f;
const float kFarHillsWhole = 0.9f;

// The least half of an edge's breadth, in metres: about what heights that coarse are out by.
const float kLeastHillEdge = 1.0f;

// How much these say of what is so far from the camera, a place or the hill that shades it.
float FarHillsShare(float away, float reach)
{
	return smoothstep(kFarHillsFrom, kFarHillsWhole, away / reach);
}

// How much of the sun's disc, of an angular radius, is over a hill so far off, for a place so far above the
// shadow of its top.
float SunOverHill(float above, float way, float sunRadius)
{
	float edge = way * sunRadius + kLeastHillEdge;
	return smoothstep(-edge, edge, above);
}

#endif
