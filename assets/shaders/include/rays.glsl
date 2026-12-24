// Rays against the scene (docs/rendering.md, "Ray tracing"): descriptor set 2 of a program that traces,
// which Render's RayScene writes each frame it has the structures built, and what a hit's surface is
// fetched by. The C++ side is Render::GpuRayInstance and Render::GpuRayGeometry
// (render/vulkan/RayScene.h). A program that includes this includes frame.glsl and vertex_streams.glsl
// first and enables GL_EXT_ray_query, GL_EXT_buffer_reference and GL_EXT_buffer_reference_uvec2.
//
// Kept out of the GLSL that also compiles as C++, which has no rays.

#ifndef JETTISON_RAYS_GLSL
#define JETTISON_RAYS_GLSL

#include "ray_scene.glsl"

// A draw, by its index, which a hit's instance carries. Its flags are 0 for one not in the structure.
struct RayInstance
{
	// The device addresses of its model's vertices (Render::Vertex), indices and stream table, and of
	// its own deformed vertices (Render::GpuDeformedVertex), zero for a draw at rest.
	uvec2 vertices;
	uvec2 indices;
	uvec2 streams;
	uvec2 deformed;
	// Where its structure's geometries start in rayGeometries.
	uint firstGeometry;
	uint flags;
	// How far off what the view draws of it a ray starts to clear what is traced of it: x in metres, y
	// more for each metre it is from the camera. The most of any draw's where the structure has none of
	// it. Set in a frame whose ambient occlusion is traced.
	vec2 lift;
	// The draw's scale on its material's glow (Instance's emissiveScale).
	vec4 emissiveScale;
};

layout(std430, set = 2, binding = 1) readonly buffer RayInstances
{
	RayInstance rayInstances[];
};

// A geometry: its first index in its model's, and its material's block (material_block.glsl).
struct RayGeometry
{
	uint firstIndex;
	uint materialOffset;
};

layout(std430, set = 2, binding = 2) readonly buffer RayGeometries
{
	RayGeometry rayGeometries[];
};

// RayInstance's flags: it is in the structure; and the view draws the very triangles it has there.
const uint kRayTraced = 1u;
const uint kRayExact = 2u;

// The low bits of an object ID, as the depth prepass writes it (Render::ObjectId): one more than the
// draw's index, 0 for the sky and for a draw past the last that has one.
const uint kDrawBits = 0xffffu;

struct RayHit
{
	// In lengths of the ray's direction.
	float distance;
	uint draw;
	uint geometry;
	uint triangle;
	vec2 barycentrics;
	// Its outside was hit, as its winding has it.
	bool front;
	mat4x3 toRender;
};

// The nearest surface along a ray in render space, false for none: as it is drawn, back faces passed
// through but for a double-sided draw's, with gl_RayFlagsCullBackFacingTrianglesEXT, or from either side
// with gl_RayFlagsNoneEXT.
bool TraceNearest(vec3 origin, vec3 direction, float least, float most, uint faces, out RayHit hit)
{
	rayQueryEXT query;
	rayQueryInitializeEXT(
	    query, rayScene, gl_RayFlagsOpaqueEXT | faces, kEveryInstance, origin, least, direction, most);
	while (rayQueryProceedEXT(query))
	{
	}
	if (rayQueryGetIntersectionTypeEXT(query, true) != gl_RayQueryCommittedIntersectionTriangleEXT)
		return false;
	hit.distance = rayQueryGetIntersectionTEXT(query, true);
	hit.draw = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(query, true));
	hit.geometry = uint(rayQueryGetIntersectionGeometryIndexEXT(query, true));
	hit.triangle = uint(rayQueryGetIntersectionPrimitiveIndexEXT(query, true));
	hit.barycentrics = rayQueryGetIntersectionBarycentricsEXT(query, true);
	hit.front = rayQueryGetIntersectionFrontFaceEXT(query, true);
	hit.toRender = rayQueryGetIntersectionObjectToWorldEXT(query, true);
	return true;
}

// Render::Vertex in words, which render/Mesh.h asserts the offsets of, where the normal is in it and in
// a deformed vertex alike, whose position each starts with, and where each has its tangent.
const uint kRayVertexWords = 26u;
const uint kRayNormalWord = 3u;
const uint kRayTangentWord = 22u;
const uint kRayDeformedTangentWord = 6u;

// The hit triangle's vertices, by their places in its model's.
uvec3 HitVertices(RayInstance instance, RayHit hit)
{
	uint first = rayGeometries[instance.firstGeometry + hit.geometry].firstIndex + hit.triangle * 3u;
	VertexWords indices = VertexWords(instance.indices);
	return uvec3(indices.words[first], indices.words[first + 1u], indices.words[first + 2u]);
}

// What each of the triangle's vertices adds to the hit.
vec3 HitShares(RayHit hit)
{
	return vec3(1.0 - hit.barycentrics.x - hit.barycentrics.y, hit.barycentrics);
}

// Whether the hit's vertices are its draw's own, deformed, and not its model's.
bool HitDeformed(RayInstance instance)
{
	return any(notEqual(instance.deformed, uvec2(0u)));
}

vec3 HitVertexVector(RayInstance instance, uint vertex, uint word)
{
	bool deformed = HitDeformed(instance);
	VertexWords from = VertexWords(deformed ? instance.deformed : instance.vertices);
	uint at = vertex * (deformed ? kDeformedVertexFloats : kRayVertexWords) + word;
	return uintBitsToFloat(uvec3(from.words[at], from.words[at + 1u], from.words[at + 2u]));
}

vec3 HitVertexNormal(RayInstance instance, uint vertex)
{
	return HitVertexVector(instance, vertex, kRayNormalWord);
}

// xyz, and the bitangent's sign in w; zero for a vertex with none.
vec4 HitVertexTangent(RayInstance instance, uint vertex)
{
	uint word = HitDeformed(instance) ? kRayDeformedTangentWord : kRayTangentWord;
	return vec4(
	    HitVertexVector(instance, vertex, word), HitVertexVector(instance, vertex, word + 1u).z);
}

// A normal of the hit's draw in render space, unit length: a normal goes by the inverse transpose, whose
// columns are the transform's cofactors but for a scale, and a mirrored transform turns those about.
vec3 HitNormalToRender(RayHit hit, vec3 normal)
{
	mat3 cofactors = mat3(
	    cross(hit.toRender[1], hit.toRender[2]), cross(hit.toRender[2], hit.toRender[0]),
	    cross(hit.toRender[0], hit.toRender[1]));
	float side = dot(hit.toRender[0], cofactors[0]) < 0.0 ? -1.0 : 1.0;
	return normalize(cofactors * normal * side);
}

// The surface's shading normal in render space.
vec3 HitNormal(RayInstance instance, RayHit hit, uvec3 vertices)
{
	vec3 shares = HitShares(hit);
	return HitNormalToRender(
	    hit, shares.x * HitVertexNormal(instance, vertices.x) +
	             shares.y * HitVertexNormal(instance, vertices.y) +
	             shares.z * HitVertexNormal(instance, vertices.z));
}

vec2 HitTexCoord(RayInstance instance, RayHit hit, uvec3 vertices, uint set)
{
	vec3 shares = HitShares(hit);
	return shares.x * FetchTexCoord(instance.streams, set, vertices.x) +
	       shares.y * FetchTexCoord(instance.streams, set, vertices.y) +
	       shares.z * FetchTexCoord(instance.streams, set, vertices.z);
}

vec4 HitColor(RayInstance instance, RayHit hit, uvec3 vertices, uint set)
{
	vec3 shares = HitShares(hit);
	return shares.x * FetchColor(instance.streams, set, vertices.x) +
	       shares.y * FetchColor(instance.streams, set, vertices.y) +
	       shares.z * FetchColor(instance.streams, set, vertices.z);
}

#endif
