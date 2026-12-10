// mesh's WRINKLES variant (docs/characters.md, "Wrinkle maps"): up to three wrinkle normal maps, each
// with a colour map, faded in over the base's by region, each region a channel of a mask the map
// reads, a mask read by any of the maps, each region weighed by instance in the frame's skin palette
// (Render::PlanDeforms), never by the material, so faces sharing a material stay one draw. A program
// that includes this includes material.glsl and mesh_tex_coords.glsl first. J58's skin program is to
// take it over.

#ifndef JETTISON_WRINKLES_GLSL
#define JETTISON_WRINKLES_GLSL

#include "normal_map.glsl"

// The frame's skin palette (frame.glsl's binding 1): an instance's regions' weights in three matrices'
// places (Render::kWrinkleMatrices), four a mask a map reads, in the maps' order and each map's masks':
// the b-th such mask's four in matrix b / 4, column b % 4.
layout(std430, set = 0, binding = 1) readonly buffer SkinPalette
{
	mat4 skinPalette[];
};

const uint kWrinkleMaps = 3u;
const uint kWrinkleMasks = 10u;

// The masks the maps read together, four regions each: Geometry::kMaxWrinkleRegions / 4.
const uint kWrinkleMaskReads = 12u;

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

// The wrinkles at a pixel: each map's weight, the normal of the base's slope faded towards theirs,
// made in the tangent frame as normal_map.glsl's MappedNormal makes it, and what they add to alpha
// squared for specular anti-aliasing.
struct Wrinkles
{
	vec3 weights;
	vec3 normal;
	float kernel;
};

// The instance's wrinkles (one more than its first palette matrix, not 0), with the program's slots of
// its three maps and ten masks, each from the first, the masks each map reads as bits (mask m bit m),
// the surface's interpolated normal and tangent, and the base map's slope and scale. A tangent of zero
// gives the interpolated normal, which the caller does not use: it reads the wrinkles whatever the
// tangent, so their derivatives are the whole quad's, and keeps them only where it is not zero. Each
// map is the whole surface as it is at its full expression, the base's detail with its creases, as
// MetaHuman's are, so its weight fades the base's slope to its own; where the maps' weights come to
// more than 1 they share it, so the sum is the same in any order. A mask or map whose slot holds its
// fallback is not read, nor a mask whose four regions weigh nothing, which every pixel of the draw
// shares, so the derivatives below are taken where the whole draw is.
Wrinkles ReadWrinkles(
    uint wrinkles, uint firstMap, uint firstMask, vec4 mapMasks, vec3 normal, vec4 tangent,
    vec2 baseSlope, float scale)
{
	Wrinkles result;
	result.weights = vec3(0.0);
	uint read = 0u;
	for (uint map = 0u; map < kWrinkleMaps; ++map)
	{
		uint masks = uint(mapMasks[map]);
		for (uint mask = 0u; mask < kWrinkleMasks && read < kWrinkleMaskReads; ++mask)
		{
			if ((masks & (1u << mask)) == 0u)
				continue;
			vec4 regions = skinPalette[wrinkles - 1u + read / 4u][read % 4u];
			++read;
			uint slot = firstMask + mask;
			if (regions == vec4(0.0) || MaterialTextureIndex(slot) == kBlackTexture)
				continue;
			result.weights[map] += dot(MaterialTexture(slot, MaterialTexCoord(slot)), regions);
		}
	}
	result.weights = clamp(result.weights, 0.0, 1.0);
	float total = result.weights.x + result.weights.y + result.weights.z;
	if (total > 1.0)
		result.weights /= total;

	vec2 slope = vec2(0.0);
	for (uint map = 0u; map < kWrinkleMaps; ++map)
	{
		uint slot = firstMap + map;
		if (MaterialTextureIndex(slot) != kFlatNormalTexture)
		{
			vec2 mapSlope = WrinkleSlope(MaterialTexture(slot, MaterialTexCoord(slot)).rg) * scale;
			slope += result.weights[map] * (mapSlope - baseSlope);
		}
	}
	vec2 dx = dFdx(slope);
	vec2 dy = dFdy(slope);
	result.kernel =
	    min(2.0 * kSpecularAaVariance * (dot(dx, dx) + dot(dy, dy)), kSpecularAaMaxKernel);

	vec3 bitangent = Bitangent(normal, tangent);
	slope += baseSlope;
	result.normal = normalize(slope.x * tangent.xyz + slope.y * bitangent + normal);
	return result;
}

// The base colour faded by each map's weight towards its colour map, the base's colour with the
// expression's flush, as MetaHuman's blood-flow maps are, from the program's slot of the first; a slot
// that holds its fallback is not read.
vec3 WrinkleColour(vec3 weights, uint firstColour, vec3 base)
{
	vec3 colour = base;
	for (uint map = 0u; map < kWrinkleMaps; ++map)
	{
		uint slot = firstColour + map;
		if (MaterialTextureIndex(slot) != kBlackTexture)
			colour += weights[map] * (MaterialTexture(slot, MaterialTexCoord(slot)).rgb - base);
	}
	return colour;
}

#endif
