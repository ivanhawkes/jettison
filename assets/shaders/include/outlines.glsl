// The frame's outlines (docs/rendering-effects.md, "Outlines"), as the CPU lists them
// (Render::GpuOutline): an object's ID names its outline by index plus one (post.glsl's
// ObjectOutline).

#ifndef JETTISON_OUTLINES_GLSL
#define JETTISON_OUTLINES_GLSL

struct Outline
{
	// rgb: linear colour, a: intensity.
	vec4 color;
	// x: 0 for the selected's line, 1 for the targeted's glow; y: the glow's width in pixels; z: how far before
	// the camera the shape is, in metres; w: how many frames of history it may keep (motion.glsl).
	vec4 style;
	// From where the shape is now, in render space, to where it was last frame, in the last frame's.
	mat4 lastFromNow;
};

layout(std430, set = 0, binding = 15) readonly buffer OutlineList
{
	Outline outlines[];
};

const float kOutlineSelected = 0.0;
const float kOutlineTargeted = 1.0;

#endif
