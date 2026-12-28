// The mesh vertex's position, normal and tangent, as Render::Vertex lays them out (render/Mesh.h), at
// rest: a deformed draw reads its own from the deform pass's output (DeformedPosition, DeformedNormal,
// DeformedTangent). The tangent's w is the bitangent's sign, and its xyz zero for a mesh with none. The
// meshlets' stages (MESHLETS) have no vertex input, and fetch theirs from the page (meshlets.glsl).
#ifndef MESHLETS
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec4 inTangent;
#endif

#include "instance.glsl"
#include "vertex_streams.glsl"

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
