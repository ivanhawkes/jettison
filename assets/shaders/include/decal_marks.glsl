// Lays the frame's decals over a surface before it is lit (docs/rendering.md, "Decals"): for the opaque programs
// (mesh.frag) and what a mirror's ray meets (reflections.glsl). Needs frame.glsl, material_block.glsl, texture_table.glsl,
// normal_map.glsl and light_list.glsl.

#ifndef JETTISON_DECAL_MARKS_GLSL
#define JETTISON_DECAL_MARKS_GLSL

#extension GL_ARB_sparse_texture_clamp : require

#include "decals.glsl"

// A decal's material is of the program mesh (MaterialCache::ResolveDecal): what is read of it, by mesh.program.yaml's order.
const uint kDecalBaseColor = 0u;
const uint kDecalEmissive = 1u;
const uint kDecalMetallicRoughness = 2u;
const uint kDecalNormalScale = 3u;
const uint kDecalEmissiveStrength = 4u;
const uint kDecalOrmTexture = 2u;
const uint kDecalNormalTexture = 3u;

// The elements an empty orm slot and an empty normal slot hold (material.glsl's kWhiteTexture and kFlatNormalTexture).
const uint kDecalWhite = 0u;
const uint kDecalFlatNormal = 2u;

// A surface is taken as seen at least this squarely where a pixel's breadth on it is found, or at its outline, where the
// vertices' normals lean from it, the breadth would be endless.
const float kLeastDecalFacing = 0.05;

// Under this share a decal changes no pixel by a step of its 8 bits.
const float kLeastDecalShare = 1.0 / 512.0;

// A surface as the decals leave it.
struct Marked
{
	vec3 colour;
	float metallic;
	float roughness;
	float occlusion;
	vec3 normal;
	// The light it gives of itself, in nits.
	vec3 glow;
};

// Where a decal's picture is read: the place, and how far it goes from a pixel to the next across and down.
struct DecalPlace
{
	vec2 at;
	vec2 right;
	vec2 down;
};

vec4 DecalTexel(uint word, DecalPlace place)
{
	return textureGradClampARB(
	    sampler2D(materialTextures[nonuniformEXT(word & kMaterialIndexMask)], materialSampler), place.at,
	    place.right, place.down, MaterialWordMinLod(word));
}

// Lays one decal over a surface at a place, whose smooth normal is given, and how far the surface goes from a pixel to the
// next across and down: from the surface itself and not from the pixels beside it, which may be of another or outside
// the box, and would each show as a line. The surface takes that much of it.
void LayDecal(Decal decal, vec3 at, vec3 facing, vec3 right, vec3 down, float takes, inout Marked marked)
{
	vec3 within = vec3(
	    dot(decal.across.xyz, at) + decal.across.w, dot(decal.up.xyz, at) + decal.up.w,
	    dot(decal.outward.xyz, at) + decal.outward.w);
	if (any(greaterThan(abs(within), vec3(1.0))))
		return;
	float share = DecalShare(facing, decal.outward, within.z) * decal.laid.z * takes;
	if (share < kLeastDecalShare)
		return;

	// Half the box to its picture's whole, whose rows run down.
	const vec2 halves = vec2(0.5, -0.5);
	vec2 stepRight = vec2(dot(decal.across.xyz, right), dot(decal.up.xyz, right)) * halves;
	vec2 stepDown = vec2(dot(decal.across.xyz, down), dot(decal.up.xyz, down)) * halves;
	vec2 breadth = abs(stepRight) + abs(stepDown);
	vec2 inside = (1.0 - abs(within.xy)) * 0.5;
	vec2 edge = clamp(inside / max(breadth, vec2(1e-9)), vec2(0.0), vec2(1.0));

	// A picture that goes once is held off its own far side, which the sampler goes round to.
	vec2 repeats = decal.laid.xy;
	uint material = decal.material.x;
	uint word = MaterialTextureWordOf(material, kDecalBaseColor);
	vec2 texel = 1.0 / vec2(textureSize(
	                 sampler2D(materialTextures[nonuniformEXT(word & kMaterialIndexMask)], materialSampler), 0));
	vec2 hold = min(max(0.5 * texel, breadth * repeats), vec2(0.5));
	vec2 picture = (within.xy * halves + 0.5) * repeats;
	picture = mix(clamp(picture, hold, 1.0 - hold), picture, greaterThan(repeats, vec2(1.0)));
	DecalPlace place = DecalPlace(picture, stepRight * repeats, stepDown * repeats);

	vec4 colour = DecalTexel(word, place) * MaterialParameterOf(material, kDecalBaseColor);
	share *= clamp(colour.a, 0.0, 1.0) * edge.x * edge.y;
	if (share < kLeastDecalShare)
		return;
	uint surface = MaterialTextureWordOf(material, kDecalOrmTexture);
	vec4 orm = (surface & kMaterialIndexMask) == kDecalWhite ? vec4(1.0) : DecalTexel(surface, place);
	vec2 metallicRoughness =
	    clamp(MaterialParameterOf(material, kDecalMetallicRoughness).xy * orm.bg, 0.0, 1.0);
	vec4 emissive = MaterialParameterOf(material, kDecalEmissive);
	vec3 glow = emissive.rgb * emissive.a * MaterialParameterOf(material, kDecalEmissiveStrength).x;
	if (any(greaterThan(glow, vec3(0.0))))
		glow *= DecalTexel(MaterialTextureWordOf(material, kDecalEmissive), place).rgb;

	// The surface's own relief shows through what is laid over it, so the picture's slopes are added to it.
	uint relief = MaterialTextureWordOf(material, kDecalNormalTexture);
	if ((relief & kMaterialIndexMask) != kDecalFlatNormal)
	{
		vec2 slope =
		    NormalSlope(DecalTexel(relief, place).xyz, MaterialParameterOf(material, kDecalNormalScale).x) *
		    share;
		marked.normal = normalize(
		    marked.normal + normalize(decal.across.xyz) * slope.x + normalize(decal.up.xyz) * slope.y);
	}
	marked.colour = mix(marked.colour, colour.rgb, share);
	marked.metallic = mix(marked.metallic, metallicRoughness.x, share);
	marked.roughness = mix(marked.roughness, metallicRoughness.y, share);
	marked.occlusion *= mix(1.0, orm.r, share);
	marked.glow = mix(marked.glow, glow, share);
}

#ifndef HITS_ALONE
// Lays the decals of a pixel's cluster over its surface, in their order.
void LayDecals(vec3 renderPosition, vec3 facing, float takes, inout Marked marked)
{
	if (decalsInView == 0u)
		return;
	mat3 toRender = transpose(mat3(frame.view));
	float depth = -dot(toRender[2], renderPosition);
	uint cluster = ClusterAt(
	    gl_FragCoord.xy, depth, frame.clusterTile.xy, frame.clusterDepth.x, frame.clusterDepth.y);
	if (cluster >= kClusterCount)
		return;
	uvec2 entry = clusterDecals[cluster];
	bool all = entry.y == kClusterAllLights;
	uint count = all ? decalsInView : entry.y;
	if (count == 0u)
		return;

	// A pixel's step across the plane the surface lies in there.
	vec3 across = toRender[0] * (2.0 * depth / (frame.clusterTile.z * abs(frame.projection[0][0])));
	vec3 down = toRender[1] * (2.0 * depth / (frame.clusterTile.w * abs(frame.projection[1][1])));
	float towards = min(dot(facing, renderPosition), -kLeastDecalFacing * length(renderPosition));
	across -= renderPosition * (dot(facing, across) / towards);
	down -= renderPosition * (dot(facing, down) / towards);
	for (uint index = 0u; index < count; ++index)
		LayDecal(
		    decals[all ? index : decalIndices[entry.x + index]], renderPosition, facing, across, down, takes,
		    marked);
}
#endif

// Lays the decals over what a ray hit, seen there so many metres broad.
void LayDecalsOnHit(vec3 at, vec3 facing, float breadth, float takes, inout Marked marked)
{
	if (decalsMirrored == 0u)
		return;
	vec3 slabs = (at - decalSlabsFrom.xyz) * decalSlabsPerMetre.xyz;
	if (any(lessThan(slabs, vec3(0.0))) || any(greaterThanEqual(slabs, vec3(float(kDecalSlabs)))))
		return;
	uvec3 firsts = (uvec3(slabs) + uvec3(0u, 1u, 2u) * kDecalSlabs) * decalSlabWords;
	vec3 right = normalize(cross(facing, abs(facing.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0)));
	vec3 down = cross(facing, right);
	for (uint word = 0u; word < decalSlabWords; ++word)
	{
		uint found = decalSlabBits[firsts.x + word] & decalSlabBits[firsts.y + word] & decalSlabBits[firsts.z + word];
		for (; found != 0u; found &= found - 1u)
			LayDecal(
			    decals[decalsInView + 32u * word + uint(findLSB(found))], at, facing, right * breadth,
			    down * breadth, takes, marked);
	}
}

#endif
