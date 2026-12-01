// mesh's WRINKLES variant (docs/characters.md, "Wrinkle maps"): up to three wrinkle normal maps faded
// in over the base's by region, each region a channel of up to four masks, each region weighed by
// instance in the frame's skin palette (Render::PlanDeforms), never by the material, so faces sharing
// a material stay one draw. A program that includes this includes material.glsl and
// mesh_tex_coords.glsl first. J58's skin program is to take it over.

#ifndef JETTISON_WRINKLES_GLSL
#define JETTISON_WRINKLES_GLSL

// The frame's skin palette (frame.glsl's binding 1): an instance's sixteen region weights in a matrix's
// place, region r in column r / 4, component r % 4, which is mask r / 4's channel r % 4.
layout(std430, set = 0, binding = 1) readonly buffer SkinPalette
{
	mat4 skinPalette[];
};

const uint kWrinkleMaps = 3u;
const uint kWrinkleMasks = 4u;

// The least z a slope is taken over, so a texel at the hemisphere's rim, as filtering and a BC5 map's
// rebuilt z can leave one, gives a steep slope rather than an infinite one: about 84 degrees.
const float kMinSlopeZ = 0.1;

// Tokuyoshi and Kaplanyan's geometric specular anti-aliasing (2019): the screen-space variance's scale
// (1 / 2 pi) and the most it widens alpha squared, their constants.
const float kSpecularAaVariance = 0.15915494;
const float kSpecularAaMaxKernel = 0.18;

// A tangent-space normal's slope (x / z, y / z), a partial-derivative map's value, so maps blend as a
// weighted sum normalised once, the same in any order. Its z is rebuilt from x and y, as a BC5 map's.
vec2 WrinkleSlope(vec2 texel)
{
	vec2 xy = texel * 2.0 - 1.0;
	float z = sqrt(max(1.0 - dot(xy, xy), kMinSlopeZ * kMinSlopeZ));
	return xy / z;
}

// A normal map's texel (0 to 1, z stored) at its scale on x and y, as a slope.
vec2 NormalSlope(vec3 texel, float scale)
{
	vec3 normal = texel * 2.0 - 1.0;
	return normal.xy * scale / max(normal.z, kMinSlopeZ);
}

// The wrinkles at a pixel: each map's weight, the normal of the base's slope with theirs added, made
// in the tangent frame as normal_map.glsl's MappedNormal makes it, and what they add to alpha squared
// for specular anti-aliasing.
struct Wrinkles
{
	vec3 weights;
	vec3 normal;
	float kernel;
};

// The instance's wrinkles (one more than its palette matrix, not 0), with the program's slots of its
// three maps and four masks, each from the first, the map each mask creases (0 to 2), the surface's
// interpolated normal and tangent (not zero), and the base map's slope. A mask or map whose slot holds
// its fallback is not read, nor a mask whose four regions weigh nothing, which every pixel of the draw
// shares, so the derivatives below are taken where the whole draw is.
Wrinkles ReadWrinkles(
    uint wrinkles, uint firstMap, uint firstMask, vec4 maskMaps, vec3 normal, vec4 tangent,
    vec2 baseSlope)
{
	Wrinkles result;
	result.weights = vec3(0.0);
	mat4 regions = skinPalette[wrinkles - 1u];
	for (uint mask = 0u; mask < kWrinkleMasks; ++mask)
	{
		uint slot = firstMask + mask;
		if (regions[mask] == vec4(0.0) || MaterialTextureIndex(slot) == kBlackTexture)
			continue;
		uint map = min(uint(maskMaps[mask]), kWrinkleMaps - 1u);
		result.weights[map] += dot(MaterialTexture(slot, MaterialTexCoord(slot)), regions[mask]);
	}
	result.weights = clamp(result.weights, 0.0, 1.0);

	vec2 slope = vec2(0.0);
	for (uint map = 0u; map < kWrinkleMaps; ++map)
	{
		uint slot = firstMap + map;
		if (MaterialTextureIndex(slot) != kFlatNormalTexture)
			slope += result.weights[map] * WrinkleSlope(MaterialTexture(slot, MaterialTexCoord(slot)).rg);
	}
	vec2 dx = dFdx(slope);
	vec2 dy = dFdy(slope);
	result.kernel =
	    min(2.0 * kSpecularAaVariance * (dot(dx, dx) + dot(dy, dy)), kSpecularAaMaxKernel);

	vec3 bitangent = tangent.w * cross(normal, tangent.xyz);
	slope += baseSlope;
	result.normal = normalize(slope.x * tangent.xyz + slope.y * bitangent + normal);
	return result;
}

#endif
