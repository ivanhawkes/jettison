// A tangent-space normal map read at a surface, MikkTSpace's way (docs/rendering.md, "Normal maps"):
// the bitangent is made per pixel, from the interpolated normal and tangent as they come, neither
// normalised, which is the convention the cook's tangents (Geometry::GenerateTangents) were made under.
// The sampled texel is the map's value, 0 to 1, and the scale glTF's normalTexture.scale.

#ifndef JETTISON_NORMAL_MAP_GLSL
#define JETTISON_NORMAL_MAP_GLSL

#include "gradient_tangent.glsl"

// The bitangent of a normal and a tangent (xyz, and w the bitangent's sign), as MikkTSpace makes it.
vec3 Bitangent(vec3 normal, vec4 tangent)
{
	return tangent.w * cross(normal, tangent.xyz);
}

// A tangent-space vector in the surface's frame: x along the tangent, y the bitangent, z the normal.
vec3 FromTangentSpace(vec3 vector, vec3 normal, vec4 tangent)
{
	return vector.x * tangent.xyz + vector.y * Bitangent(normal, tangent) + vector.z * normal;
}

// The unit normal a texel makes of the surface's: normal and tangent.xyz interpolated from the vertex
// stage, tangent.w the bitangent's sign. A vertex with no tangent (zero) leaves the normal as it is.
vec3 MappedNormal(vec3 normal, vec4 tangent, vec3 texel, float scale)
{
	if (dot(tangent.xyz, tangent.xyz) == 0.0)
		return normalize(normal);
	vec3 tangentSpace = texel * 2.0 - 1.0;
	tangentSpace.xy *= scale;
	return normalize(FromTangentSpace(tangentSpace, normal, tangent));
}

// The least z a slope is taken over, so a texel at the hemisphere's rim, as filtering and a BC5 map's
// rebuilt z can leave one, gives a steep slope rather than an infinite one: about 84 degrees.
const float kMinSlopeZ = 0.1;

// A normal map's texel (0 to 1, z stored) at its scale on x and y, as a slope.
vec2 NormalSlope(vec3 texel, float scale)
{
	vec3 normal = texel * 2.0 - 1.0;
	return normal.xy * scale / max(normal.z, kMinSlopeZ);
}

#endif
