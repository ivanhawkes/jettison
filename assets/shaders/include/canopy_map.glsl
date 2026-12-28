// The frame's canopy (Render::Canopy): canopy.glsl's leaves over each place about the camera.

#ifndef JETTISON_CANOPY_MAP_GLSL
#define JETTISON_CANOPY_MAP_GLSL

#include "canopy.glsl"
#include "frame.glsl"

layout(set = 0, binding = 35) uniform sampler2DArray canopyMap;

// What LeavesAbove takes, over a place on the ground, in render space; nought past the last square.
vec3 CanopyAt(vec2 at)
{
	vec2 near = (at - frame.canopy[0].xz) * frame.canopy[0].w;
	vec2 off = abs(near * 2.0 - 1.0);
	float gone = smoothstep(1.0 - kCanopyGivesWay, 1.0, max(off.x, off.y));
	vec3 canopy = vec3(0.0);
	if (gone < 1.0)
		canopy = textureLod(canopyMap, vec3(near, 0.0), 0.0).rgb * (1.0 - gone);
	if (gone > 0.0)
		canopy += textureLod(canopyMap, vec3((at - frame.canopy[1].xz) * frame.canopy[1].w, 1.0), 0.0).rgb * gone;
	return canopy;
}

// Whether the frame has trees; without, nothing reads its canopy.
bool HasCanopy()
{
	return frame.canopy[0].w > 0.0;
}

#endif
