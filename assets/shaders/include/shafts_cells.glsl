// The images of a view's grid as its three programs have them (Render::ShaftGrid): the set after those of what each
// traces. Needs frame.glsl.

#ifndef JETTISON_SHAFTS_CELLS_GLSL
#define JETTISON_SHAFTS_CELLS_GLSL

#include "shafts.glsl"

// Binding 0 is what each cell sends to the camera, in nits, of all the lamps' light, as if nothing shadowed it, and then
// (shafts_sum.comp) of all light, shadowed; a: 1 in a cell that has or is about anything to light. Binding 1 is this frame's sample of what is not shadowed, rgb: of the lamps'
// light by colour, a: of the sun's, each kNoSample for a cell that has none to tell of and kHiddenSample more for one that is hidden; and bindings 2 and 3 the mean of those over the
// frames, this one's and the last's. Binding 4 is the light added up from the camera to each cell's far side.
#ifndef SHAFTS_SET
#define SHAFTS_SET 2
#endif

// Render::ShaftsPush.
layout(push_constant) uniform Shafts
{
	// From render space to the last frame's clip space, by where the haze was then.
	mat4 toLast;
	// x: 1 where the last frame left a grid that can be gone on from.
	vec4 history;
} shafts;

vec2 ShaftsProjection()
{
	return vec2(frame.projection[0][0], frame.projection[1][1]);
}

vec3 ShaftsPlaceInRender(vec3 at)
{
	return transpose(mat3(frame.view)) * ShaftsPoint(at, frame.haze.cells.xyz, ShaftsProjection());
}

// How far about a fog its light is worked out, in metres and in shares of how far off that is, to its sides and along the
// way: as far as what reads the grid at its edge takes in, two cells and a little.
const vec2 kAboutFogSides = vec2(0.05, 0.06);
const vec2 kAboutFogAlong = vec2(0.2, 0.125);

// Whether a cell may be in a fog or about it, by the balls about both, before that is worked out.
bool MayBeAboutFog(Fog fog, vec3 middle, float radius)
{
	vec3 off = fog.about.xyz - middle;
	float near = fog.about.w + radius + kAboutFogAlong.x + kAboutFogAlong.y * length(middle);
	return dot(off, off) < near * near;
}

// The metres along a way from the camera that are in a fog or about it: none where the second is no more than the first.
vec2 AboutFog(Fog fog, vec3 way)
{
	vec3 at = FogPlace(fog, vec3(0.0));
	vec3 goes = FogWay(fog, way);
	float nearest = max(-dot(at, goes) / max(dot(goes, goes), 1.0e-20), 0.0);
	float about = kAboutFogSides.x + kAboutFogSides.y * nearest;
	float enters = 0.0;
	float leaves = kHazeFarthest;
	for (uint axis = 0u; axis < 3u; ++axis)
	{
		float side = 1.0 + about * length(fog.toBox[axis].xyz);
		float along = abs(goes[axis]) < kHazeAlongFace ? kHazeAlongFace : goes[axis];
		float low = (-side - at[axis]) / along;
		float high = (side - at[axis]) / along;
		enters = max(enters, min(low, high));
		leaves = min(leaves, max(low, high));
	}
	if (leaves <= enters)
		return vec2(0.0);
	return vec2(
	    enters - kAboutFogAlong.x - kAboutFogAlong.y * enters, leaves + kAboutFogAlong.x + kAboutFogAlong.y * leaves);
}

#endif
