// The mesh vertex's position, normal and tangent, as Render::Vertex lays them out (render/Mesh.h), at
// rest: a deformed draw reads its own from the deform pass's output (DeformedPosition, DeformedNormal,
// DeformedTangent). The tangent's w is the bitangent's sign, and its xyz zero for a mesh with none. The
// meshlets' stages (MESHLETS) have no vertex input, and fetch theirs from the page (meshlets.glsl).
#ifndef MESHLETS
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec4 inTangent;
#endif

#include "vertex_streams.glsl"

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
	// cones (MeshletCones); z, as bits, its first of the meshlet check's (meshlets.glsl's MeshletKept).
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

layout(std430, set = 0, binding = 11) readonly buffer Instances
{
	Instance instances[];
};

// The frame's deformed vertices, as the deform pass left them (deform.comp, frame.glsl): a deformed
// instance's own, at its model's vertex indices from where its skin.x says.
layout(std430, set = 0, binding = 17) readonly buffer DeformedVertices
{
	float deformedVertices[];
};

vec3 DeformedPosition(Instance instance, uint vertex)
{
	uint at = (instance.skin.x + vertex) * kDeformedVertexFloats;
	return vec3(deformedVertices[at], deformedVertices[at + 1u], deformedVertices[at + 2u]);
}

vec3 DeformedNormal(Instance instance, uint vertex)
{
	uint at = (instance.skin.x + vertex) * kDeformedVertexFloats + 3u;
	return vec3(deformedVertices[at], deformedVertices[at + 1u], deformedVertices[at + 2u]);
}

vec4 DeformedTangent(Instance instance, uint vertex)
{
	uint at = (instance.skin.x + vertex) * kDeformedVertexFloats + 6u;
	return vec4(
	    deformedVertices[at], deformedVertices[at + 1u], deformedVertices[at + 2u],
	    deformedVertices[at + 3u]);
}
