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
const float kBlurredShadowFrames = 32.0f;

// The blur's radius, in pixels, where rays differ most, however near what stops them is.
const float kNoisyBlur = 3.0f;

// The blur of a lamp's edge that stays once the history is whole, as a share of how wide the edge is: a few dozen
// places in a lamp are too few for one that is much of the view across, and show as grain. As little as this makes the
// edge no wider to speak of.
const float kSettledBlur = 0.25f;

// The blur's taps either side of a pixel, across and then down: near enough together that neighbours share most
// of theirs, as neighbours that do not differ by noise, which temporal anti-aliasing takes for thin things and
// holds (temporal.glsl's IsThin).
const int kShadowBlurTaps = 4;

// The pixels on a side of a tile that changes are looked for by: enough rays for their mean to say something,
// and few enough to be about one edge.
const int kShadowTile = 8;

// How many times what chance allows a tile's rays may be from its history before that is worth less, and from
// how many it is worth nothing. As few as this because the rays of a tile are spread over the disc, not cast
// at random (PixelShares), and are held against the history where they started.
const float kChanceDeviations = 1.0f;
const float kChangedDeviations = 2.0f;

// The least variance a tile's mean is taken to have, so that rounding in what is wholly lit is no change.
const float kLeastTileVariance = 1e-5f;

// How far under a surface's horizon a light may stand and a ray still be traced: a normal map leans a surface
// that far towards it. Below, the surface is in its own way.
const float kLeastHorizon = -0.3f;

// The share of the strongest lamp's light on a surface that the next one's is from which its shadow is not all
// soft: nearer to as strong, it goes to the hard one, which it is where the two are equal.
const float kRivalLamp = 0.5f;

const float kSoftTurn = 6.28318531f;

// The place in the unit disc of the frame's ray, evenly by area: Halton's sequence of 2 and 3, moved on out from
// the middle and round it by the pixel's own shares (PixelShares), so a tile's rays in one frame are over the
// whole disc, as one pixel's in turn are.
vec2 DiscPlace(int index, vec2 shares)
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
	float angle = kSoftTurn * (thirds + shares.y);
	float radius = sqrt(fract(halves + shares.x));
	return vec2(radius * cos(angle), radius * sin(angle));
}

// A pixel's two shares, each spread evenly among any few neighbours: by the plastic number's sequence (Roberts,
// "The Unreasonable Effectiveness of Quasirandom Sequences", 2018), and by interleaved gradient noise (Jimenez,
// "Next Generation Post Processing in Call of Duty: Advanced Warfare", 2014).
vec2 PixelShares(int x, int y)
{
	return vec2(
	    fract(0.75487767f * float(x) + 0.56984029f * float(y)),
	    fract(52.9829189f * fract(0.06711056f * float(x) + 0.00583715f * float(y))));
}

// A place in the unit disc as one in the square from -1 to 1, as evenly by area.
vec2 SquarePlace(vec2 place)
{
	return vec2(2.0f * dot(place, place) - 1.0f, 2.0f * fract(atan(place.y, place.x) / kSoftTurn + 1.0f) - 1.0f);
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

// How far a caster is from a surface, for PenumbraPixels, where the light is a lamp so far away and not the sun: the
// edge widens as the caster nears the lamp. No nearer than nearest.
float LampReach(float reach, float lampDistance, float nearest)
{
	return reach * lampDistance / max(lampDistance - reach, nearest);
}

// How soft a surface's shadow by its strongest lamp is, given the light that one and the next send it. Only one lamp
// has a mask at a pixel, so where the choice changes both have their hard shadows, and there is no line.
float LampSoftness(float strongest, float next)
{
	return smoothstep(0.0f, 1.0f - kRivalLamp, 1.0f - next / max(strongest, 1e-30f));
}

// The lamp a pixel's mask is of, in four bytes' shares: its number in the first two, which is 0 for none, and its
// softness.
const uint kMostLamps = 65535u;

vec4 PackLamp(uint number, float softness)
{
	return vec4(float(number & 255u) / 255.0f, float(number >> 8) / 255.0f, softness, 0.0f);
}

uint LampNumber(vec4 packed)
{
	return uint(packed.x * 255.0f + 0.5f) | (uint(packed.y * 255.0f + 0.5f) << 8);
}

// How much one ray's light varies where a history is that, a quarter at most: of the history with half a lit ray
// and half a shadowed one more (Jeffreys' rule), since a young one is all of either, which says little of the
// rays to come.
float RayVariance(float history, float age)
{
	float likely = (history * age + 0.5f) / (age + 1.0f);
	return likely * (1.0f - likely);
}

// What one ray says against a history (x, y, z), summed over a tile: how far its light is from the history's;
// the variance chance gives that; and how much further it is, squared, than chance has it. The first finds an
// edge that has moved on, by its sign, and the last a thin shadow that has, whose two sides cancel in the first.
vec3 ShadowEvidence(float light, float history, float age)
{
	float variance = RayVariance(history, age) * (1.0f + 1.0f / max(age, 1.0f));
	float off = light - history;

	// One ray's square says nothing beside one other's, and a pixel's next is chosen to be far from its last.
	return vec3(off, variance, (off * off - variance) * (1.0f - 1.0f / max(age, 1.0f)));
}

// The whole of the light in a history's first half, its mean.
const float kWholeShadowLight = 65535.0f;

// A history's second half: how many frames are in it, of 63 at most, over how far its surface was from the
// camera's plane, in metres, to a hundredth or so of that; 0 for none. The depths told apart are 2 to the
// power of kLeastDepthPower and up, and none past where shadows are traced matters.
const uint kDepthBits = 10u;
const uint kDepthSteps = (1u << kDepthBits) - 1u;
const float kLeastDepthPower = -6.0f;
const float kDepthPowers = 17.0f;

uint PackShadowAge(float age, float viewDepth)
{
	float share = clamp((log2(viewDepth) - kLeastDepthPower) / kDepthPowers, 0.0f, 1.0f);
	return (uint(age) << kDepthBits) | uint(share * float(kDepthSteps) + 0.5f);
}

float ShadowAge(uint packed)
{
	return float(packed >> kDepthBits);
}

float ShadowAgeDepth(uint packed)
{
	return exp2(float(packed & kDepthSteps) / float(kDepthSteps) * kDepthPowers + kLeastDepthPower);
}

// How unlike in depth, as a share of it, what a history is of may be from a surface and still be that one: a
// little, and as far as the surface itself goes back over the pixels between, given how much that is in one, as a
// share too; but never so far that a thing before another is it.
const float kSameDepthShare = 0.02f;
const float kPixelsBetween = 2.0f;
const float kMostSlopeShare = 0.1f;

bool SameSurface(float viewDepth, float historyDepth, float slope)
{
	float most = kSameDepthShare + min(slope * kPixelsBetween, kMostSlopeShare);
	return abs(historyDepth / viewDepth - 1.0f) <= most;
}

// What a tile says, by the sum of its rays' evidence. The tiles are read between their middles, where a thin shadow's two
// sides, in two of them, would cancel by their signs.
vec3 TileChange(vec3 sum)
{
	return vec3(abs(sum.x), sum.y, sum.z) / float(kShadowTile * kShadowTile);
}

// The share of its age a history keeps, by what the tiles say.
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

// How wide the blur is, in pixels, about a history of so many frames, near an edge half that wide. Where a face
// all but meets the sun edge on, it is its own caster: its rays differ with no edge about, and are blurred for that.
float ShadowBlurRadius(float penumbra, float history, float age)
{
	float noisy = kNoisyBlur * 4.0f * RayVariance(history, age);
	return max(penumbra, noisy) * clamp(1.0f - (age - 1.0f) / (kBlurredShadowFrames - 1.0f), 0.0f, 1.0f);
}

// What a tap of the blur weighs, the nearer the more.
float ShadowBlurWeight(int tap)
{
	return 1.0f - abs(float(tap)) / float(kShadowBlurTaps + 1);
}

#endif
