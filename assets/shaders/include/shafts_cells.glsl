// The images of a view's grid as its three programs have them (Render::ShaftGrid): the set after those of what each
// traces. Needs frame.glsl.

#ifndef JETTISON_SHAFTS_CELLS_GLSL
#define JETTISON_SHAFTS_CELLS_GLSL

#include "shafts.glsl"

// Binding 0 is what each cell sends to the camera, in nits, of all the lamps' light, as if nothing shadowed it, and then
// (shafts_sum.comp) of all light, shadowed. Binding 1 is this frame's sample of what is not shadowed, rgb: of the lamps'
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

#endif
