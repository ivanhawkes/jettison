// Soft shadows' arithmetic (docs/rendering.md, "Soft shadows"): where in a light's disc a pixel's one ray goes
// each frame, how wide the shadow's edge is there, what the frames before are worth, and how far the noise
// that is left is blurred.
//
// It is written in the subset of GLSL that GLM also compiles as C++, as post.glsl is: no swizzles, no out
// parameters, no struct constructors, float literals with an f suffix.

#ifndef JETTISON_SOFT_SHADOWS_GLSL
#define JETTISON_SOFT_SHADOWS_GLSL

// The places in the disc a pixel's rays take in turn, after which they repeat: as many as a still history
// holds, so it always has each of them once.
const int kDiscPlaces = 32;

// The most frames a history counts as, of a surface that is still on the screen and of one that moves, whose
// history blurs a little each time it is read between texels.
const float kStillShadowFrames = 32.0f;
const float kMovingShadowFrames = 12.0f;

// The movement, in pixels a frame, from which a history is a moving one's.
const float kMovingShadowSpeed = 0.25f;

// The widest blur's radius, in pixels, which is also the widest penumbra's told apart, and the frames of
// history from which there is none: the rays taken so far are then the shadow's own shape.
const float kMostShadowBlur = 16.0f;
const float kBlurredShadowFrames = 16.0f;

// The blur's taps, on a spiral, and the golden angle between them.
const int kShadowBlurTaps = 12;
const float kGoldenAngle = 2.39996323f;

// The pixels on a side of a tile that changes are looked for by: enough rays for their mean to say something,
// and few enough to be about one edge.
const int kShadowTile = 8;

// How many times what chance allows a tile's rays may be from its history before that is worth less, and from
// how many it is worth nothing.
const float kChanceDeviations = 3.0f;
const float kChangedDeviations = 5.0f;

// The least variance a tile's mean is taken to have, so that rounding in what is wholly lit is no change.
const float kLeastTileVariance = 1e-5f;

// How far under a surface's horizon a light may stand and a ray still be traced: a normal map leans a surface
// that far towards it. Below, the surface is in its own way.
const float kLeastHorizon = -0.3f;

const float kSoftTurn = 6.28318531f;

// The place in the unit disc of the frame's ray, evenly by area: Halton's sequence of 2 and 3, turned by the
// pixel's own share of a turn, so neighbours' rays differ.
vec2 DiscPlace(int index, float turn)
{
	float halves = 0.0f;
	float share = 0.5f;
	for (int left = index % kDiscPlaces + 1; left > 0; left /= 2)
	{
		halves += share * float(left % 2);
		share *= 0.5f;
	}
	float thirds = 0.0f;
	share = 1.0f / 3.0f;
	for (int left = index % kDiscPlaces + 1; left > 0; left /= 3)
	{
		thirds += share * float(left % 3);
		share /= 3.0f;
	}
	float angle = kSoftTurn * (thirds + turn);
	float radius = sqrt(halves);
	return vec2(radius * cos(angle), radius * sin(angle));
}

// A pixel's share of a turn, spread evenly among any few neighbours (Jimenez, "Next Generation Post
// Processing in Call of Duty: Advanced Warfare", 2014).
float PixelTurn(int x, int y)
{
	return fract(52.9829189f * fract(0.06711056f * float(x) + 0.00583715f * float(y)));
}

// The way to a place in a light's disc, of an angular radius, about the way to its middle.
vec3 TowardsDisc(vec3 toLight, vec2 place, float angularRadius)
{
	vec3 aside = abs(toLight.y) < 0.9f ? vec3(0.0f, 1.0f, 0.0f) : vec3(1.0f, 0.0f, 0.0f);
	vec3 across = normalize(cross(aside, toLight));
	vec3 up = cross(toLight, across);
	return normalize(toLight + (across * place.x + up * place.y) * tan(angularRadius));
}

// Half the width of the shadow's edge from a caster that far from the surface, in pixels there, away metres
// from the camera; at most the widest blur.
float PenumbraPixels(float reach, float angularRadius, float away, float pixelAngle)
{
	return min(reach * tan(angularRadius) / max(away * pixelAngle, 1e-12f), kMostShadowBlur);
}

// What one ray says against a history (x, y, z), summed over a tile: how far its light is from the history's;
// the variance chance gives that; and how much further it is, squared, than chance has it. The first finds an
// edge that has moved on, by its sign, and the last a thin shadow that has, whose two sides cancel in the first.
vec3 ShadowEvidence(float light, float history, float age)
{
	float variance = history * (1.0f - history);
	float past = 1.0f / max(age, 1.0f);
	float off = light - history;
	return vec3(off, variance * (1.0f + past), off * off - variance * (1.0f + 2.0f * past));
}

// The share of its age a history keeps, by the mean of a tile's evidence.
float ShadowKept(vec3 evidence)
{
	float rays = float(kShadowTile * kShadowTile);
	float deviation = sqrt(max(evidence.y, 0.0f) / rays + kLeastTileVariance);
	float off = max(abs(evidence.x), evidence.z) / deviation;
	return clamp((kChangedDeviations - off) / (kChangedDeviations - kChanceDeviations), 0.0f, 1.0f);
}

// The most frames a history counts as, by how far its surface moved on the screen.
float MostShadowFrames(vec2 motion)
{
	return mix(
	    kStillShadowFrames, kMovingShadowFrames, min(length(motion) / kMovingShadowSpeed, 1.0f));
}

// How wide the blur is, in pixels, of an edge half that wide after so many frames.
float ShadowBlurRadius(float penumbra, float age)
{
	return penumbra * clamp(1.0f - (age - 1.0f) / (kBlurredShadowFrames - 1.0f), 0.0f, 1.0f);
}

// A tap of the blur, in the unit disc.
vec2 ShadowBlurTap(int tap, float turn)
{
	float angle = kGoldenAngle * float(tap) + kSoftTurn * turn;
	float radius = sqrt((float(tap) + 0.5f) / float(kShadowBlurTaps));
	return vec2(radius * cos(angle), radius * sin(angle));
}

#endif
