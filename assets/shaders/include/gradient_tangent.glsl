// A tangent frame from a pixel's derivatives, for a texture coordinate set the vertices carry no
// tangent for. Written in the subset of GLSL that GLM also accepts, so the render suite runs it as C++.

#ifndef JETTISON_GRADIENT_TANGENT_GLSL
#define JETTISON_GRADIENT_TANGENT_GLSL

// A tangent (xyz, and w the bitangent's sign, as normal_map.glsl's Bitangent takes it) from how the
// position and the set's coordinates change across the pixel (Schüler's cotangent frame): along
// increasing u in the surface, its bitangent along increasing v, as the cook's MikkTSpace tangents
// are on their own set. The frame is turned by the screen's handedness, which Vulkan's y, running
// down, reverses, so it holds either way up. Zero where the coordinates do not change across the
// pixel.
vec4 GradientTangent(vec3 normal, vec3 dpdx, vec3 dpdy, vec2 duvdx, vec2 duvdy)
{
	vec3 dp2perp = cross(dpdy, normal);
	vec3 dp1perp = cross(normal, dpdx);
	float handedness = dot(normal, cross(dpdx, dpdy)) < 0.0f ? -1.0f : 1.0f;
	vec3 alongU = (dp2perp * duvdx.x + dp1perp * duvdy.x) * handedness;
	vec3 alongV = (dp2perp * duvdx.y + dp1perp * duvdy.y) * handedness;
	if (dot(alongU, alongU) == 0.0f)
		return vec4(0.0f);
	vec3 tangent = normalize(alongU);
	return vec4(tangent, dot(cross(normal, tangent), alongV) < 0.0f ? -1.0f : 1.0f);
}

#endif
