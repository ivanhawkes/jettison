// The grid a view's lit haze is worked out in (docs/rendering.md, "Light shafts"): cells across and down the view and
// away from it, each deeper than the one before, after Wronski, "Volumetric Fog" (SIGGRAPH 2014), and Hillaire,
// "Physically Based and Unified Volumetric Rendering in Frostbite" (SIGGRAPH 2015). shafts_light.comp lights each,
// shafts_steady.comp steadies what is shadowed of it over the frames, and shafts_sum.comp adds them up from the camera.
//
// Written in the subset of GLSL that GLM also compiles: the render suite runs it as C++.

#ifndef JETTISON_SHAFTS_GLSL
#define JETTISON_SHAFTS_GLSL

#include "view.glsl"

// How far ahead the grid goes, in metres: past it the haze is lit by the sun alone, which nothing shadows there. Wronski's
// is 50 to 128.
const float kShaftsReach = 64.0f;

// How much deeper the last cell is than the first, as a power of e: at 64 deep the first is 8 cm and one 10 m off 70.
const float kShaftsDeepening = 4.0f;

// The workgroup of each of the grid's programs, cells on a side; the sum's is a column's.
const uint kShaftsGroup = 4u;
const uint kShaftsColumnGroup = 8u;

// The most a cell sends, in nits: under a half float's largest.
const float kShaftsMostLight = 60000.0f;

// Added to the sample of a cell that is behind the surface seen there. What lights a wall's far side is not in the room, so
// a cell before it has none of it; and one that a figure hides is steady by when the figure has passed.
const float kHiddenSample = 2.0f;

// What a cell's sample is of light that none of comes there, for none is of a share of it.
const float kNoSample = -1.0f;

// The view depth a share of the way through the grid's cells is at, and back.
JETTISON_VIEW_INLINE float ShaftsDepth(float share)
{
	return kShaftsReach * (exp(kShaftsDeepening * share) - 1.0f) / (exp(kShaftsDeepening) - 1.0f);
}

JETTISON_VIEW_INLINE float ShaftsShare(float depth)
{
	return log(1.0f + depth / kShaftsReach * (exp(kShaftsDeepening) - 1.0f)) / kShaftsDeepening;
}

// The view-space point at a place in the grid, in cells.
JETTISON_VIEW_INLINE vec3 ShaftsPoint(vec3 at, vec3 cells, vec2 projectionScale)
{
	return ViewPointAtDepth(
	    vec2(at.x, at.y), vec2(cells.x, cells.y), projectionScale, ShaftsDepth(at.z / cells.z));
}

// Where in the grid a view-space point is, each way from 0 to 1.
JETTISON_VIEW_INLINE vec3 ShaftsPlace(vec3 view, vec2 projectionScale)
{
	float depth = max(-view.z, 1.0e-6f);
	return vec3(
	    0.5f + 0.5f * view.x * projectionScale.x / depth, 0.5f + 0.5f * view.y * projectionScale.y / depth,
	    ShaftsShare(depth));
}

#endif
