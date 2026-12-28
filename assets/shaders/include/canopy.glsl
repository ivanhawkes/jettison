// How trees' leaves dim the light of the sky and the sun for what is under and among them, and what they and the ground
// send back of it (docs/rendering.md, "Light under trees"): the arithmetic, which light_reach.glsl reads the frame's
// canopy for. Compiled as C++ too (Render::Canopy's tests).

#ifndef JETTISON_CANOPY_GLSL
#define JETTISON_CANOPY_GLSL

// The squares the canopy is drawn on about the camera, a fine one and one kCanopyCoarser times as broad, and the texels
// along a side of either.
const uint kCanopyLevels = 2u;
const uint kCanopyCoarser = 8u;
const uint kCanopySide = 256u;

// How much of a square's edge, of half its side, it gives way to the next over.
const float kCanopyGivesWay = 0.12f;

// The share of the light a leaf meets that goes on from it, sent back or let through: a beech's.
// shortcut: one for every tree, until a wood is of trees whose leaves are of another colour.
const vec3 kLeafSends = vec3(0.143f, 0.226f, 0.031f);

// What a leaf lets through for what it sends back (Hagemeier and Leuschner, 2019).
const float kLeafLetsThrough = 0.875f;

// What the ground under trees sends back.
const vec3 kWoodFloor = vec3(0.08f, 0.11f, 0.035f);

// How much of a wood's leaves count, as they stand in clumps with gaps between.
const float kLeavesClump = 0.85f;

// The light that comes to a leaf, for what comes to any place as high: it stands among the others of its branch, and what
// is lit best is the gaps.
const float kLeafAmongLeaves = 0.6f;

// What dims by them, over a leaf's own area of them: a leaf that sends light on dims it by the root of what it does not,
// here for all colours alike.
const float kLeavesDim = 0.9f;

// The area a leaf stops of light, for its own, however it is turned, and that for the sky's light, which comes at a
// slant: from the 45 degrees about the zenith, and from the rest, each fitted to the integral over its directions, the
// second between a surface that faces up and one that faces level.
const float kLeafStops = 0.5f;
const float kZenithStopped = 0.60f;
const float kSideStopped = 1.10f;

// Whole for a way halfway between two of the five a place's light is counted from: the cosine there is one over the root
// of two.
const float kQuarterWide = 1.414f;

// The least the sun is taken to stand over the horizon by, as a sine.
const float kLeastSunHeight = 0.15f;

// The area of leaf over the ground above a height, metre over metre, of what the canopy has there: r all of it, g and b
// that times the heights it goes up to and comes down to.
float LeavesAbove(vec3 canopy, float height)
{
	if (canopy.r < 1e-4f)
		return 0.0f;
	float highest = canopy.g / canopy.r;
	float lowest = canopy.b / canopy.r;
	return canopy.r * clamp((highest - height) / max(highest - lowest, 0.1f), 0.0f, 1.0f);
}

// The light at a place among trees: the share of the open sky's that comes from about the zenith and from each side, +x,
// -x, +z and -z; what leaves and the ground send on to it, over pi: from above, from the leaves beside it, and from
// below; how much of what is below on each side is outside the wood, which is lit as in the open; how far it is under
// trees at all, 0 for not; and how far a leaf there is one that nothing near keeps the light from.
struct Shelter
{
	float zenith;
	vec4 sides;
	vec3 scattered;
	vec3 beside;
	vec3 beneath;
	vec4 outside;
	float cover;
	float gap;
};

// Of the leaves above it where it stands and to each side, and of all of them there; and the light of the open sky and of
// the sun on level ground, over pi.
Shelter ShelterOf(float above, vec4 sides, float whole, vec4 sidesWhole, vec3 sky, vec3 sun, float sunHeight)
{
	const float dims = kLeavesClump * kLeavesDim;
	float sunStopped = kLeavesClump * kLeafStops / max(sunHeight, kLeastSunHeight);
	Shelter shelter;
	shelter.zenith = exp(-kZenithStopped * dims * above);
	shelter.sides = exp(-kSideStopped * dims * sides);

	// The sun's light by itself is gone sooner than all that comes of it, by what the leaves send on.
	vec3 skyHere = sky * (0.5f * shelter.zenith + 0.125f * dot(shelter.sides, vec4(1.0f)));
	vec3 sunHere = sun * exp(-sunStopped * above * sqrt(1.0f - kLeafSends));
	shelter.scattered = sunHere - sun * exp(-sunStopped * above);
	shelter.beside = kLeafSends * 0.25f * (skyHere + sunHere);

	// The ground is seen from among the leaves as far off as the sides are, sunlit where no tree is.
	float around = (whole + dot(sidesWhole, vec4(1.0f))) / 5.0f;
	float open = exp(-sunStopped * kLeavesDim * around);
	float through = exp(-kSideStopped * dims * (whole - above));
	shelter.beneath = mix(shelter.beside, kWoodFloor * open * (sky + sun), through);
	shelter.outside = through * exp(-kSideStopped * dims * sidesWhole);
	shelter.cover = 1.0f - exp(-around);
	shelter.gap = shelter.zenith;
	return shelter;
}

// How open a tree's leaf is to what comes to its place, for what ambient occlusion has it: under trees that sees only the
// nearest of its branch's, and half of what it says is taken.
float AccessAmongLeaves(Shelter shelter, float access)
{
	return mix(kLeafAmongLeaves * (0.5f + 0.5f * access), access, shelter.gap);
}

// The same for a place that is seen, along a unit way towards who sees it, over whom so much leaf stands: leaves that let
// it be seen let the sky in as well from round where it is seen from, if that is in the open. What a wood shows of itself
// from outside is the part of it that is lit.
Shelter SeenShelter(Shelter shelter, vec3 toViewer, float overViewer)
{
	float open = exp(-kSideStopped * kLeavesClump * kLeavesDim * overViewer);
	vec3 way = min(abs(toViewer) * kQuarterWide, vec3(1.0f)) * open;
	vec4 across = vec4(
	    toViewer.x > 0.0f ? way.x : 0.0f, toViewer.x > 0.0f ? 0.0f : way.x, toViewer.z > 0.0f ? way.z : 0.0f,
	    toViewer.z > 0.0f ? 0.0f : way.z);
	shelter.zenith = mix(shelter.zenith, 1.0f, toViewer.y > 0.0f ? way.y : 0.0f);
	shelter.sides = mix(shelter.sides, vec4(1.0f), across);
	shelter.outside = mix(shelter.outside, vec4(1.0f), across);
	shelter.gap = max(shelter.zenith, open);
	return shelter;
}

// The light on a surface that faces a way there, over pi, for the open sky's on it.
vec3 ShelteredLight(Shelter shelter, vec3 normal, vec3 open)
{
	// Of a surface's view, by the cosine: all that is over the horizon; of that, the 45 degrees about the zenith, which a
	// square goes through exactly facing up, level and down; and the rest by its sides.
	float over = 0.5f + 0.5f * normal.y;
	float top = 0.091f + normal.y * (0.25f + 0.159f * normal.y);
	vec4 towards = vec4(normal.x, -normal.x, normal.z, -normal.z) + 1.0f;
	towards *= towards;
	towards /= 4.0f + 2.0f * (normal.x * normal.x + normal.z * normal.z);
	float comes = shelter.zenith * top + dot(shelter.sides, towards) * (over - top);
	float hidden = over - comes;
	float under = 1.0f - over;
	float outside = under * dot(shelter.outside, towards);
	return open * (comes + outside) + shelter.scattered * over + shelter.beside * hidden +
	       shelter.beneath * (under - outside);
}

#endif
