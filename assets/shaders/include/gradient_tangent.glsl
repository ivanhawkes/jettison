// A tangent frame from a pixel's derivatives, for a texture coordinate set the vertices carry no
// tangent for. Written in the subset of GLSL that GLM also accepts, so the render suite runs it as C++.

#ifndef JETTISON_GRADIENT_TANGENT_GLSL
#define JETTISON_GRADIENT_TANGENT_GLSL

// A tangent (xyz, and w the bitangent's sign, as normal_map.glsl's Bitangent takes it) from how the
// position and the set's coordinates change across the pixel: the way the surface goes as u increases
// with v held, its bitangent's as v does with u held, as the cook's MikkTSpace tangents are on their
// own set, a sheared one's too. The same whichever way up the screen is, since both changes turn with
// it. Zero where the coordinates do not span the pixel.
vec4 GradientTangent(vec3 normal, vec3 dpdx, vec3 dpdy, vec2 duvdx, vec2 duvdy)
{
	float area = duvdx.x * duvdy.y - duvdy.x * duvdx.y;
	float turned = area < 0.0f ? -1.0f : 1.0f;
	vec3 alongU = (dpdx * duvdy.y - dpdy * duvdx.y) * turned;
	vec3 alongV = (dpdy * duvdx.x - dpdx * duvdy.x) * turned;
	alongU = alongU - normal * dot(normal, alongU);
	if (area == 0.0f || dot(alongU, alongU) == 0.0f)
		return vec4(0.0f);
	vec3 tangent = normalize(alongU);
	return vec4(tangent, dot(cross(normal, tangent), alongV) < 0.0f ? -1.0f : 1.0f);
}

#endif
