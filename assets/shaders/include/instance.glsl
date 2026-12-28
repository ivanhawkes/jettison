#ifndef JETTISON_INSTANCE_GLSL
#define JETTISON_INSTANCE_GLSL

// An instance's meshlet.y for one a recording's view draws none of, only asking for its pages (meshlet.task).
const float kMeshletsAhead = -1.0;

// The frame's instances: every draw is instanced, and an instance's transform and skin are here,
// found by gl_InstanceIndex, which counts from the draw's first instance. The C++ side is
// Render::GpuInstance (render/vulkan/FrameData.h).
struct Instance
{
	// Object space to render space.
	mat4 model;
	// x: where the instance's deformed vertices start in the frame's, y: 1 when it is deformed,
	// z: one more than its body's index in the frame's body list, 0 for none (frame.glsl), w: its
	// object ID, which the depth prepass writes (post.glsl's ObjectOutline).
	uvec4 skin;
	// A scale on the material's glow, by channel: rgb a tint, a the intensity's scale.
	vec4 emissiveScale;
	// What its meshlets are culled with (meshlet_cull.glsl): x the transform's largest scale, y its
	// cones (MeshletCones), kMeshletsAhead for one just out of the view; z, as bits, its first of the
	// meshlet check's (meshlets.glsl's MeshletKept).
	// And w, how far what rays hit of it may stray from what is drawn of it (mesh_stage.glsl).
	vec4 meshlet;
	// One more than the skin palette's matrix that holds its wrinkle regions' weights, 0 for none
	// (wrinkles.glsl).
	uint wrinkles;
	// The share of its pixels it draws, by the dither's value at each, from fadeFrom to fadeIn
	// (fade_in.glsl): how far it has faded in since it was first drawn, and for a level it is changing
	// from, the rest of what its new one leaves.
	float fadeIn;
	float fadeFrom;
	// How far its model's meshlets have cross-faded from the cut before its last pages came to the one
	// now (meshlet.mesh), 1 where they are not, and for a draw on the indexed path.
	float cutFade;
};

// still_things.comp writes them by address.
#ifndef STILL_THINGS
layout(std430, set = 0, binding = 11) readonly buffer Instances
{
	Instance instances[];
};
#endif

#endif
