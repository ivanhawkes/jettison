// What temporal anti-aliasing reads of the last frame, in the frame's set: each of the
// view's opaque instances' transform and pose then (binding 24, Render::GpuMotions), the deformed vertices
// then (25), and where the frame's surfaces were then (26, temporal_depths.comp).

#ifndef JETTISON_MOTION_GLSL
#define JETTISON_MOTION_GLSL

#include "temporal.glsl"

struct InstanceMotion
{
	// To the last frame's render space.
	mat4 lastModel;
	// Where its deformed vertices began in the last frame's, and how many there were; none for one that
	// was not deformed.
	uint firstVertex;
	uint vertices;
	// How many frames of history it may keep: none for one not drawn then.
	float frames;
	float unused;
};

// still_things.comp writes them by address.
#ifndef STILL_THINGS
layout(std430, set = 0, binding = 24) readonly buffer Motions
{
	// The last frame's render space to its screen, with no jitter.
	mat4 lastViewProjection;
	// xy: how far the frame is drawn off the pixels' middles, in pixels; z: how many frames of history the
	// sky may keep, and with it whether the frame has any; w: 1 where a light has come on or gone out since
	// the last frame.
	vec4 jitter;
	// Where on its screen the last frame drew each thing this one does not: its least and greatest corners, in
	// pixels, and nothing for the rest.
	vec4 gone[kMostGone];
	InstanceMotion motions[];
};
#endif

#ifdef MOTION_VERTICES
layout(std430, set = 0, binding = 25) readonly buffer LastDeformedVertices
{
	float lastDeformed[];
};

// A vertex's position in the last frame's pose, or as it is given where there is none to be had.
vec3 LastPosition(InstanceMotion motion, uint vertex, vec3 position)
{
	if (vertex >= motion.vertices)
		return position;
	uint at = (motion.firstVertex + vertex) * kDeformedVertexFloats;
	return vec3(lastDeformed[at], lastDeformed[at + 1u], lastDeformed[at + 2u]);
}
#endif

#endif
