// The ground of a terrain's tile (docs/terrain.md, "Materials"): up to eight materials, laid by weights and
// blended where they meet by their relief, so that gravel fills the low places of the grass. The layout is
// ground.program.yaml's; the textures of a tile's weights and its material are the cook's
// (source/tools/cook/Terrain.h).
//
// BlendGround is all of the blend: a place on the tile and how fast it changes over the screen go in, and a
// surface comes out. It knows nothing of the camera, so what moves the place it is given, as parallax does,
// or keeps what it gave, as a cache does, is put round it and not in it.

#ifndef JETTISON_GROUND_GLSL
#define JETTISON_GROUND_GLSL

const uint kGroundMaterials = 8u;

// x: tiles a metre, one over a tile's side; y: how many materials it has.
const uint kGround = 0u;
// Two for each material: x: repeats of its textures a metre, y: the depth of its relief in metres, z: its
// normal map's scale, w: its roughness; then rgb: its colour, a: how metallic it is.
const uint kGroundLayers = 2u;

// Eight of each in turn, then the weights, four materials an image.
const uint kGroundColor = 0u;
const uint kGroundNormal = kGroundMaterials;
const uint kGroundOrm = 2u * kGroundMaterials;
const uint kGroundWeights = 3u * kGroundMaterials;

#ifdef GROUND

#include "normal_map.glsl"

// The variant that blends the four strongest at a pixel and not three.
layout(constant_id = 0) const uint kVariants = 0u;
const uint kVariantFourth = 1u << 0u;
const uint kGroundMost = 4u;
const uint kGroundBlended = (kVariants & kVariantFourth) != 0u ? kGroundMost : 3u;

// How far under the highest of what lies at a place another still shows, as a share of the relief there: less
// is a harder line between two materials, and at one they fade into each other.
const float kGroundBand = 0.2;

// The same where nothing there has any relief, in metres: next to none, and then they fade.
const float kGroundLeastBand = 1.0e-4;

// How squarely the ground has to face an axis for its textures to be laid along that axis at all, the cosine
// of the angle at which it faces all three alike: so there are never more than two, and one up to 35 degrees
// from level (Quilez, "Biplanar mapping").
const float kGroundLeastFacing = 0.57735027;

struct GroundSurface
{
	vec3 colour;
	// In the tile's axes, of unit length.
	vec3 normal;
	float occlusion;
	float roughness;
	float metallic;
};

// What of its textures a place reads: where, and how fast that changes over the screen.
struct GroundLookup
{
	vec2 at;
	vec2 dx;
	vec2 dy;
};

// A place laid along an axis: its image upright on a side, and along +Z on a top.
vec2 AlongAxis(vec3 place, uint axis)
{
	return axis == 0u ? vec2(place.z, -place.y) : axis == 1u ? place.xz : vec2(place.x, -place.y);
}

// A slope in the image so laid, of a normal map's x and y, as a tilt in the tile's axes.
vec3 TiltAlongAxis(vec2 slope, uint axis)
{
	return axis == 0u   ? vec3(0.0, slope.y, slope.x)
	       : axis == 1u ? vec3(slope.x, 0.0, -slope.y)
	                    : vec3(slope.x, slope.y, 0.0);
}

// A pixel's own choice of texture, which its neighbours in a draw need not share.
vec4 GroundTexture(uint slot, GroundLookup lookup)
{
	uint word = MaterialTextureWord(slot);
	return textureGradClampARB(
	    sampler2D(materialTextures[nonuniformEXT(word & kMaterialIndexMask)], materialSampler), lookup.at,
	    lookup.dx, lookup.dy, MaterialWordMinLod(word));
}

// Held to a tile's edges, whose texels the cook makes the same in the tiles either side.
vec4 GroundWeights(uint image, GroundLookup lookup)
{
	return textureGrad(
	    sampler2D(materialTextures[MaterialTextureIndex(kGroundWeights + image)], edgeSampler), lookup.at,
	    lookup.dx, lookup.dy);
}

// The strongest materials at a place, strongest first, and their shares, which add up to one: the next
// one's weight is taken from each, so that one that loses its place among them has faded out by then.
void StrongestMaterials(
    GroundLookup place, uint count, out uint chosen[kGroundMost + 1u], out float shares[kGroundMost + 1u])
{
	for (uint index = 0u; index <= kGroundMost; ++index)
	{
		chosen[index] = 0u;
		shares[index] = 0.0;
	}
	shares[0] = 1.0;
	if (count <= 1u)
		return;
	shares[0] = 0.0;
	vec4 weights[2] = vec4[2](GroundWeights(0u, place), vec4(0.0));
	if (count > 4u)
		weights[1] = GroundWeights(1u, place);
	for (uint material = 0u; material < count; ++material)
	{
		uint moved = material;
		float weight = weights[material / 4u][material % 4u];
		for (uint index = 0u; index <= kGroundBlended; ++index)
			if (weight > shares[index])
			{
				float lesser = shares[index];
				uint its = chosen[index];
				shares[index] = weight;
				chosen[index] = moved;
				weight = lesser;
				moved = its;
			}
	}
	float next = shares[kGroundBlended];
	float whole = 0.0;
	for (uint index = 0u; index < kGroundBlended; ++index)
	{
		shares[index] -= next;
		whole += shares[index];
	}

	// All as strong as the next: any of them will do.
	if (whole <= 0.0)
		shares[0] = whole = 1.0;
	for (uint index = 0u; index < kGroundBlended; ++index)
		shares[index] /= whole;
}

// The ground at a place on its tile, in metres from the tile's corner, that changes by so much from one
// pixel to the next across the screen and down it, where the ground's own normal is that, of unit length.
GroundSurface BlendGround(vec3 place, vec3 placeDx, vec3 placeDy, vec3 normal)
{
	vec4 ground = MaterialParameter(kGround);
	uint chosen[kGroundMost + 1u];
	float shares[kGroundMost + 1u];
	StrongestMaterials(
	    GroundLookup(place.xz * ground.x, placeDx.xz * ground.x, placeDy.xz * ground.x), uint(ground.y),
	    chosen, shares);

	// The axis it faces most squarely, and the next.
	vec3 facing = abs(normal);
	uint axes[2];
	axes[0] = facing.y >= facing.x && facing.y >= facing.z ? 1u : facing.x >= facing.z ? 0u : 2u;
	uint after = (axes[0] + 1u) % 3u;
	uint last = (axes[0] + 2u) % 3u;
	axes[1] = facing[after] >= facing[last] ? after : last;
	vec2 square = max(vec2(facing[axes[0]], facing[axes[1]]) - kGroundLeastFacing, vec2(0.0));
	float second = square.y / max(square.x + square.y, 1.0e-6);
	float laid[2] = float[2](1.0 - second, second);

	vec4 colours[kGroundMost];
	vec3 tilts[kGroundMost];
	vec3 orms[kGroundMost];
	float relief = 0.0;
	for (uint index = 0u; index < kGroundBlended; ++index)
	{
		colours[index] = vec4(0.0);
		tilts[index] = vec3(0.0);
		orms[index] = vec3(0.0);
		if (shares[index] <= 0.0)
			continue;
		vec4 layer = MaterialParameter(kGroundLayers + 2u * chosen[index]);
		vec4 tint = MaterialParameter(kGroundLayers + 2u * chosen[index] + 1u);
		for (uint side = 0u; side < 2u; ++side)
		{
			if (laid[side] <= 0.0)
				continue;
			GroundLookup lookup = GroundLookup(
			    AlongAxis(place, axes[side]) * layer.x, AlongAxis(placeDx, axes[side]) * layer.x,
			    AlongAxis(placeDy, axes[side]) * layer.x);
			colours[index] += GroundTexture(kGroundColor + chosen[index], lookup) * laid[side];
			tilts[index] += TiltAlongAxis(
			                    NormalSlope(
			                        GroundTexture(kGroundNormal + chosen[index], lookup).xyz, layer.z),
			                    axes[side]) *
			                laid[side];
			orms[index] += GroundTexture(kGroundOrm + chosen[index], lookup).rgb * laid[side];
		}
		colours[index].rgb *= tint.rgb;
		orms[index].gb *= vec2(layer.w, tint.a);

		// Now how high it is there, in metres: its surface at nought.
		colours[index].a = (colours[index].a - 1.0) * layer.y;
		relief += shares[index] * layer.y;
	}

	// Each is lifted by its share of the relief there is, so the stronger comes to the top, its high places
	// first (Mishkinis, "Advanced Terrain Texture Splatting"). Its share weighs what shows too, or one of
	// next to none would have its highest stones stand in full.
	float top = -1.0e9;
	for (uint index = 0u; index < kGroundBlended; ++index)
		if (shares[index] > 0.0)
			top = max(top, colours[index].a + relief * shares[index]);
	float band = max(relief * kGroundBand, kGroundLeastBand);
	vec3 colour = vec3(0.0);
	vec3 tilt = vec3(0.0);
	vec3 orm = vec3(0.0);
	float shown = 0.0;
	for (uint index = 0u; index < kGroundBlended; ++index)
	{
		if (shares[index] <= 0.0)
			continue;
		float shows = shares[index] * max(colours[index].a + relief * shares[index] - top + band, 0.0);
		colour += colours[index].rgb * shows;
		tilt += tilts[index] * shows;
		orm += orms[index] * shows;
		shown += shows;
	}
	orm /= shown;
	return GroundSurface(colour / shown, normalize(normal + tilt / shown), orm.r, orm.g, orm.b);
}

#endif
#endif
