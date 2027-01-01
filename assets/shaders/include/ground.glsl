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

#include "ground_blend.glsl"

// x: tiles a metre, one over a tile's side; y: how many materials it has, none for a cluster seen from far off;
// z: one where it has its far image.
const uint kGround = 0u;
// Two for each material: x: repeats of its textures a metre, y: the depth of its relief in metres, z: its
// normal map's scale, w: its roughness; then rgb: its colour, a: how metallic it is.
const uint kGroundLayers = 2u;
// x: the road's strip's repeats a metre along it, y: under which alpha it is broken away, z: its normal map's
// scale, w: its roughness.
const uint kGroundRoad = kGroundLayers + 2u * kGroundMaterials;

// x: the kinds of plant on it, a bit each, y, z: what its heights go from and to, w: how far off the furthest of the
// plants is drawn; and then how dark the ground is under each of the first eight, four and four.
const uint kGroundPlants = kGroundRoad + 1u;
const uint kGroundShades = kGroundPlants + 1u;

// Of a model set into the ground, y: how many of its materials the weights have; and then the terrain's rules by
// slope, x, y: from and to, in degrees, z: of which material, w: one for a rule there is.
const uint kGroundLandform = kGroundShades + 2u;
const uint kGroundRules = kGroundLandform + 1u;
const uint kGroundMostRules = 4u;

// Of the maps laid over the ground: x one where it has their colour, y one where it has their normal.
const uint kGroundOver = kGroundRules + kGroundMostRules;

// The kinds of plant on it past the first twenty-four, a bit each, as many to a part.
const uint kGroundKinds = kGroundOver + 1u;

// Eight of each in turn, then the weights, four materials an image.
const uint kGroundColor = 0u;
const uint kGroundNormal = kGroundMaterials;
const uint kGroundOrm = 2u * kGroundMaterials;
const uint kGroundWeights = 3u * kGroundMaterials;

// Where the road lies, and its strip's colour, normal map and orm map.
const uint kGroundRoadPlaces = kGroundWeights + 2u;
const uint kGroundRoadColor = kGroundRoadPlaces + 1u;
const uint kGroundRoadNormal = kGroundRoadPlaces + 2u;
const uint kGroundRoadOrm = kGroundRoadPlaces + 3u;

// The far image: the ground's colour, and in its alpha its occlusion, the mean of its materials' times how much
// of the sky the place sees.
const uint kGroundFar = kGroundRoadOrm + 1u;

// How much of each kind of plant grows, four an image, and the tile's heights.
const uint kGroundCover = kGroundFar + 1u;
const uint kGroundHeights = kGroundCover + 3u;

// The colour of the maps laid over the tile times how much they cover, and in its alpha that.
const uint kGroundOverColor = kGroundHeights + 1u;

// The mean of the normals of the maps laid over the tile, by its own axes and times how much they cover, each part
// from -1 to 1 about byte 128, and in its alpha that.
const uint kGroundOverNormal = kGroundOverColor + 1u;

// The roughness of ground of which nothing but its far image is read.
const float kGroundFarRoughness = 0.9f;

#ifdef GROUND

#include "colour.glsl"
#include "normal_map.glsl"
#include "plants.glsl"

// The variant that blends the four strongest at a pixel and not three.
layout(constant_id = 0) const uint kVariants = 0u;
const uint kVariantFourth = 1u << 0u;
// The variant with a road.
const uint kVariantRoad = 1u << 1u;
// The variant with plants on it.
const uint kVariantPlants = 1u << 2u;
// The variant of a model set into the ground.
const uint kVariantLandform = 1u << 3u;
// The variant with maps laid over it.
const uint kVariantOver = 1u << 4u;
const uint kGroundBlended = (kVariants & kVariantFourth) != 0u ? kGroundMost : 3u;

// How far off, in metres, the far image begins to take over from the materials, and has: their textures repeat
// every few metres, which shows from there on.
const float kGroundFarFrom = 40.0;
const float kGroundFarWhole = 200.0;

// How far off, in metres, the materials' light and dark finer than the far image's texels begins to leave it, and
// has. It lies over the far image's colour until then, for a texel is several pixels broad at 200 m; and a repeat is
// in what is coarser, which is left out.
const float kGroundFineFrom = 400.0;
const float kGroundFineWhole = 800.0;

// The darkest the ground is under plants, however many kinds there are.
const float kMostPlantShade = 0.85;

// The most that what normals a texel of a map is the mean of widens the square of the ground's roughness squared
// (kSpecularAaMaxKernel, include/wrinkles.glsl).
const float kGroundMostSpread = 0.18;

// Past any texture's levels: its mean.
const float kGroundCoarsest = 16.0;

// The share of the sky that a model set into the ground has to see to be tinted whole, as a cliff's face does: less
// and the ground whose map it is lies over it, as over a cave.
const float kGroundTintedSky = 0.4;

// A step of the far image's alpha: no mean occlusion it is divided by is less.
const float kGroundLeastOcclusion = 1.0 / 255.0;

// How squarely the ground has to face an axis for its textures to be laid along that axis at all, the cosine
// of the angle at which it faces all three alike: so there are never more than two, and one up to 35 degrees
// from level (Quilez, "Biplanar mapping").
const float kGroundLeastFacing = 0.57735027;

// The metres over which a road's strip fades at its end and where it meets another road, and how far either
// side of its cut its alpha does.
const float kRoadEndFade = 0.25;
const float kRoadCutBand = 0.1;

const float kRoadTurn = 6.28318531;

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
#ifdef SHOWS_VIEW
	if (ShowsChecker() && (slot < kGroundNormal || slot == kGroundRoadColor))
	{
		viewSlot = slot;
		return Checker(slot, lookup.at, lookup.dx, lookup.dy);
	}
#endif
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

// Lays the terrain's rules by slope over what is there, by how a model set into the ground leans itself: the
// weights have them by the ground's own slope, under a cliff or over a cave.
void LayRules(vec3 normal, inout float weights[kGroundMaterials])
{
	float lean = degrees(acos(clamp(normal.y, -1.0, 1.0)));
	for (uint index = 0u; index < kGroundMostRules; ++index)
	{
		vec4 rule = MaterialParameter(kGroundRules + index);
		if (rule.w <= 0.0)
			return;
		float over = clamp((lean - rule.x) / (rule.y - rule.x), 0.0, 1.0);
		for (uint material = 0u; material < kGroundMaterials; ++material)
			weights[material] *= 1.0 - over;
		weights[uint(rule.z)] += over;
	}
}

// The strongest materials at a place and their shares (KeepStrongest).
void StrongestMaterials(
    GroundLookup place, vec3 normal, uint count, out uint chosen[kGroundKept],
    out float shares[kGroundKept])
{
	bool landform = (kVariants & kVariantLandform) != 0u;
	uint weighed = landform ? uint(MaterialParameter(kGroundLandform).y) : count;
	vec4 first = weighed > 1u ? GroundWeights(0u, place) : vec4(1.0, 0.0, 0.0, 0.0);
	vec4 second = weighed > 4u ? GroundWeights(1u, place) : vec4(0.0);
	float weights[kGroundMaterials] = float[kGroundMaterials](
	    first.x, first.y, first.z, first.w, second.x, second.y, second.z, second.w);
	if (landform)
		LayRules(normal, weights);
	KeepStrongest(weights, count, kGroundBlended, chosen, shares);
}

// Where the road lies at a texel of its image (StripImage, source/tools/cook/Roads.h), counted from the tile's
// corner, on which the first one's middle is. The image has one level, being smooth, and its edge is the
// next tile's.
vec4 RoadAt(vec2 texel, vec2 size)
{
	return textureLod(
	    sampler2D(materialTextures[MaterialTextureIndex(kGroundRoadPlaces)], edgeSampler),
	    (texel + 0.5) / size, 0.0);
}

// Lays the road's strip, its lines and ruts, over what is there. How far across the road a place is says
// which way the road runs too, by how it changes over the ground.
void LayRoad(vec3 place, vec3 placeDx, vec3 placeDy, vec3 normal, inout GroundSurface ground)
{
	vec2 size = vec2(textureSize(
	    sampler2D(materialTextures[MaterialTextureIndex(kGroundRoadPlaces)], edgeSampler), 0));
	float texels = MaterialParameter(kGround).x * (size.x - 1.0);
	vec2 at = place.xz * texels;
	vec4 here = RoadAt(at, size);
	if (here.w <= 0.0 || abs(here.x) >= 0.5)
		return;

	// To the texel beside it that is on the tile.
	vec2 beside = vec2(at.x * 2.0 > size.x ? -1.0 : 1.0, at.y * 2.0 > size.y ? -1.0 : 1.0);
	vec2 across = vec2(
	                  RoadAt(at + vec2(beside.x, 0.0), size).x - here.x,
	                  RoadAt(at + vec2(0.0, beside.y), size).x - here.x) *
	              beside * texels;
	vec2 right = across / max(length(across), 1.0e-6);
	vec2 ahead = vec2(right.y, -right.x);

	// Its image's top is ahead.
	vec4 road = MaterialParameter(kGroundRoad);
	GroundLookup lookup = GroundLookup(
	    vec2(here.x + 0.5, -atan(here.z, here.y) / kRoadTurn),
	    vec2(dot(placeDx.xz, across), -dot(placeDx.xz, ahead) * road.x),
	    vec2(dot(placeDy.xz, across), -dot(placeDy.xz, ahead) * road.x));
	vec4 colour = GroundTexture(kGroundRoadColor, lookup);
	float shows = smoothstep(road.y - kRoadCutBand, road.y + kRoadCutBand, colour.a) *
	              min(here.w / kRoadEndFade, 1.0);
	vec2 slope = NormalSlope(GroundTexture(kGroundRoadNormal, lookup).xyz, road.z);
	vec3 orm = GroundTexture(kGroundRoadOrm, lookup).rgb;
	vec2 tilt = right * slope.x + ahead * slope.y;
	ground.colour = mix(ground.colour, colour.rgb, shows);
	ground.normal =
	    normalize(mix(ground.normal, normalize(normal + vec3(tilt.x, 0.0, tilt.y)), shows));
	ground.occlusion = mix(ground.occlusion, orm.r, shows);
	ground.roughness = mix(ground.roughness, orm.g * road.w, shows);
	ground.metallic = mix(ground.metallic, 0.0, shows);
}

// The axis the ground faces most squarely and the next, and how much of what is laid along each shows.
void AxesLaid(vec3 normal, out uint axes[2], out float laid[2])
{
	vec3 facing = abs(normal);
	axes[0] = facing.y >= facing.x && facing.y >= facing.z ? 1u : facing.x >= facing.z ? 0u : 2u;
	uint after = (axes[0] + 1u) % 3u;
	uint last = (axes[0] + 2u) % 3u;
	axes[1] = facing[after] >= facing[last] ? after : last;
	vec2 square = max(vec2(facing[axes[0]], facing[axes[1]]) - kGroundLeastFacing, vec2(0.0));
	float second = square.y / max(square.x + square.y, 1.0e-6);
	laid = float[2](1.0 - second, second);
}

// The ground at a place on its tile, in metres from the tile's corner, that changes by so much from one
// pixel to the next across the screen and down it, where the ground's own normal is that and the one it is lit by
// that, each of unit length, the maps over it have that colour (LaidTint), and these are the strongest materials.
GroundSurface BlendGround(
    vec3 place, vec3 placeDx, vec3 placeDy, vec3 normal, vec3 lit, vec4 over, uint chosen[kGroundKept],
    float shares[kGroundKept])
{
	uint axes[2];
	float laid[2];
	AxesLaid(normal, axes, laid);

	vec4 colours[kGroundMost];
	vec3 tilts[kGroundMost];
	vec3 orms[kGroundMost];
	float heights[kGroundMost];
	float relief = 0.0;
	for (uint index = 0u; index < kGroundBlended; ++index)
	{
		colours[index] = vec4(0.0);
		tilts[index] = vec3(0.0);
		orms[index] = vec3(0.0);
		heights[index] = 0.0;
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

		// Each by its own mean, so that where one gives way to another both are the map's colour.
		if ((kVariants & kVariantOver) != 0u && over.a > 0.0)
			colours[index].rgb *= LaidTint(
			    over, tint.rgb * textureLod(
			                         sampler2D(
			                             materialTextures[nonuniformEXT(
			                                 MaterialTextureIndex(kGroundColor + chosen[index]))],
			                             materialSampler),
			                         vec2(0.5), kGroundCoarsest)
			                         .rgb);
		orms[index].gb *= vec2(layer.w, tint.a);

		// Now how high it is there, in metres: its surface at nought.
		heights[index] = (colours[index].a - 1.0) * layer.y;
		relief += shares[index] * layer.y;
	}

	float shows[kGroundMost];
	ShowHighest(heights, shares, relief, kGroundBlended, shows);
	vec3 colour = vec3(0.0);
	vec3 tilt = vec3(0.0);
	vec3 orm = vec3(0.0);
	float shown = 0.0;
	for (uint index = 0u; index < kGroundBlended; ++index)
	{
		if (shares[index] <= 0.0)
			continue;
		colour += colours[index].rgb * shows[index];
		tilt += tilts[index] * shows[index];
		orm += orms[index] * shows[index];
		shown += shows[index];
	}
	orm /= shown;
	return GroundSurface(colour / shown, normalize(lit + tilt / shown), orm.r, orm.g, orm.b);
}

// How light the materials are at a place, as BlendGround has it, over their mean across so many metres.
float FineLight(
    vec3 place, vec3 placeDx, vec3 placeDy, vec3 normal, uint chosen[kGroundKept],
    float shares[kGroundKept], float across)
{
	vec3 broadDx = placeDx * max(across / max(length(placeDx), 1.0e-6), 1.0);
	vec3 broadDy = placeDy * max(across / max(length(placeDy), 1.0e-6), 1.0);
	uint axes[2];
	float laid[2];
	AxesLaid(normal, axes, laid);
	float light = 0.0;
	for (uint index = 0u; index < kGroundBlended; ++index)
		for (uint side = 0u; side < 2u; ++side)
		{
			float share = shares[index] * laid[side];
			if (share <= 0.0)
				continue;
			float repeats = MaterialParameter(kGroundLayers + 2u * chosen[index]).x;
			vec2 at = AlongAxis(place, axes[side]) * repeats;
			vec3 fine = GroundTexture(
			                kGroundColor + chosen[index],
			                GroundLookup(
			                    at, AlongAxis(placeDx, axes[side]) * repeats,
			                    AlongAxis(placeDy, axes[side]) * repeats))
			                .rgb;
			vec3 broad = GroundTexture(
			                 kGroundColor + chosen[index],
			                 GroundLookup(
			                     at, AlongAxis(broadDx, axes[side]) * repeats,
			                     AlongAxis(broadDy, axes[side]) * repeats))
			                 .rgb;
			light += share * Luminance(fine) / max(Luminance(broad), 1.0e-3);
		}
	return light;
}

// The light the plants on it keep from the ground, by how much of each kind there is, as far off as they are drawn. No
// ray and no map has them, so this is all the shadow they cast.
void ShadeUnderPlants(GroundLookup lookup, float away, inout GroundSurface surface)
{
	float distance = MaterialParameter(kGroundPlants).w * frame.closeShadow.z;
	if (distance <= 0.0)
		return;
	float shade =
	    dot(GroundTexture(kGroundCover, lookup), MaterialParameter(kGroundShades)) +
	    dot(GroundTexture(kGroundCover + 1u, lookup), MaterialParameter(kGroundShades + 1u));
	surface.colour *= 1.0 - min(shade, kMostPlantShade) * PlantsLeft(away, distance, 1.0);
}

// What an image of the maps has at a place on its tile.
vec4 GroundLaid(uint image, GroundLookup lookup)
{
	uint word = MaterialTextureWord(image);
	return textureGradClampARB(
	    sampler2D(materialTextures[word & kMaterialIndexMask], edgeSampler), lookup.at, lookup.dx,
	    lookup.dy, MaterialWordMinLod(word));
}

// The normal the ground is lit by under the maps' normals, and in w how much their spread within a texel widens the
// square of its roughness squared: a mean of many is the shorter the further apart they are (Toksvig, "Mipmapping
// Normal Maps").
vec4 GroundLeant(GroundLookup lookup, vec3 normal)
{
	vec4 texel = GroundLaid(kGroundOverNormal, lookup);
	vec3 laid = (texel.xyz * 255.0 - 128.0) / 127.0;
	if (texel.a <= 0.0)
		return vec4(normal, 0.0);
	float share = clamp(length(laid) / texel.a, 0.01, 1.0);
	return vec4(
	    normalize(normal * (1.0 - texel.a) + laid),
	    texel.a * min(2.0 * (1.0 - share) / share, kGroundMostSpread));
}

// The ground as it is seen from so many metres away, its place as BlendGround has it and how much of the sky a
// model set into it sees there: near, its materials; far off, its far image, on which nothing repeats; between the
// two, some of each, which have the same mean. A road's strip is laid over either.
GroundSurface GroundSeen(
    vec3 place, vec3 placeDx, vec3 placeDy, vec3 normal, float away, float sky)
{
	vec4 ground = MaterialParameter(kGround);
	uint count = uint(ground.y);
	GroundLookup lookup =
	    GroundLookup(place.xz * ground.x, placeDx.xz * ground.x, placeDy.xz * ground.x);
	uint chosen[kGroundKept];
	float shares[kGroundKept];
	StrongestMaterials(lookup, normal, count, chosen, shares);
	float far =
	    count == 0u ? 1.0 : ground.z * smoothstep(kGroundFarFrom, kGroundFarWhole, away);
	vec4 over = (kVariants & kVariantOver) != 0u ? MaterialParameter(kGroundOver) : vec4(0.0);
#ifdef SHOWS_VIEW
	// The far image and the maps over it are pictures of the ground, and no texture that is laid on it.
	if (ShowsChecker())
	{
		ground.z = 0.0;
		far = count == 0u ? 1.0 : 0.0;
		over.x = 0.0;
	}
#endif
	vec4 lit = over.y > 0.0 ? GroundLeant(lookup, normal) : vec4(normal, 0.0);
	GroundSurface surface = GroundSurface(vec3(0.0), lit.xyz, 1.0, 1.0, 0.0);
#ifdef SHOWS_VIEW
	if (ShowsChecker())
		surface.colour = kCheckerNone;
#endif
	if (far < 1.0)
	{
		vec4 laid = over.x > 0.0 ? GroundLaid(kGroundOverColor, lookup) : vec4(0.0);
		if ((kVariants & kVariantLandform) != 0u)
			laid *= min(sky / kGroundTintedSky, 1.0);
		surface = BlendGround(place, placeDx, placeDy, normal, lit.xyz, laid, chosen, shares);
	}
	if (ground.z > 0.0)
	{
		uint word = MaterialTextureWord(kGroundFar);
		vec4 image = textureGradClampARB(
		    sampler2D(materialTextures[word & kMaterialIndexMask], edgeSampler), lookup.at, lookup.dx,
		    lookup.dy, MaterialWordMinLod(word));

		// The mean of its materials' occlusion, roughness and metallic.
		vec3 mean = count == 0u ? vec3(1.0, kGroundFarRoughness, 0.0) : vec3(0.0);
		for (uint index = 0u; index < min(count, kGroundBlended); ++index)
			if (shares[index] > 0.0)
			{
				uint slot = MaterialTextureIndex(kGroundOrm + chosen[index]);
				uint layer = kGroundLayers + 2u * chosen[index];
				mean += textureLod(
				            sampler2D(materialTextures[nonuniformEXT(slot)], materialSampler), vec2(0.5),
				            kGroundCoarsest)
				            .rgb *
				        vec3(1.0, MaterialParameter(layer).w, MaterialParameter(layer + 1u).a) *
				        shares[index];
			}
		float seen = min(image.a / max(mean.r, kGroundLeastOcclusion), 1.0);
		float fine = 1.0 - smoothstep(kGroundFineFrom, kGroundFineWhole, away);
		if (count > 0u && far > 0.0 && fine > 0.0)
		{
			float texel = 1.0 / (ground.x * float(textureSize(
			                                    sampler2D(
			                                        materialTextures[word & kMaterialIndexMask],
			                                        edgeSampler),
			                                    0)
			                                    .x));
			image.rgb *= mix(
			    1.0, FineLight(place, placeDx, placeDy, normal, chosen, shares, texel), fine);
		}
		surface.colour = mix(surface.colour, image.rgb, far);
		surface.normal = normalize(mix(surface.normal, lit.xyz, far));
		surface.occlusion = mix(surface.occlusion * seen, image.a, far);
		surface.roughness = mix(surface.roughness, mean.g, far);
		surface.metallic = mix(surface.metallic, mean.b, far);
	}
	if (lit.w > 0.0)
		surface.roughness = pow(min(pow(surface.roughness, 4.0) + lit.w, 1.0), 0.25);
	if ((kVariants & kVariantRoad) != 0u)
		LayRoad(place, placeDx, placeDy, normal, surface);
	if ((kVariants & kVariantPlants) != 0u)
		ShadeUnderPlants(lookup, away, surface);
	return surface;
}

#endif
#endif
