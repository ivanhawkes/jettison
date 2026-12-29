// The frame's local lights by cluster (docs/rendering.md, "Clustered lights"), and how each reaches a point: for
// the lit programs (lighting.glsl), puffs of smoke (puff_light.glsl) and the soft shadows' rays to a lamp
// (shadow_rays.frag). Needs frame.glsl.

#ifndef JETTISON_LIGHT_LIST_GLSL
#define JETTISON_LIGHT_LIST_GLSL

#include "clusters.glsl"
#include "light_shapes.glsl"
#include "texture_table.glsl"

// Each cluster's lights, as cluster_lights.comp wrote them: x the offset of its first entry in the
// index list, y how many it has, or kClusterAllLights (ClusterLightCount, ClusterLight).
layout(std430, set = 0, binding = 8) readonly buffer ClusterGrid
{
	uvec2 clusterLights[];
};

// The light list's indices, cluster by cluster. The count of entries reserved comes first: the
// assignment program's allocator, which no fragment reads.
layout(std430, set = 0, binding = 9) readonly buffer LightIndexList
{
	uint lightIndexCount;
	uint lightIndices[];
};

// How many lights a cluster's surfaces are shaded with, and which one is at an index of them.
uint ClusterLightCount(uvec2 entry)
{
	return entry.y == kClusterAllLights ? frame.counts.x : entry.y;
}

uint ClusterLight(uvec2 entry, uint index)
{
	return entry.y == kClusterAllLights ? index : lightIndices[entry.x + index];
}

// What the pipeline knows of besides plain lights, nothing until a scene has any (PipelineCache::FitLights): lights with a
// shape or a picture, probes, and decals. The code for them takes registers from every pixel, and would have one a plain lamp
// lights cost a third more.
const uint kFitsShapes = 1u << 0u;
const uint kFitsProbes = 1u << 1u;
const uint kFitsDecals = 1u << 2u;
layout(constant_id = 5) const uint kFitsLights = kFitsShapes | kFitsProbes | kFitsDecals;

// A light's shape, kShapeNone for all while none is known of.
uint ShapeOf(Light light)
{
	return (kFitsLights & kFitsShapes) == 0u ? kShapeNone : LightShape(light.directionType.w);
}

// The least a way strays from a profile's axis, as a sine, to have an angle round it.
const float kLeastProfileSine = 1e-6;

// The texels along a side of a profile's image (the cook's Profile.cpp), whose last row is of the way behind.
const float kProfileSide = 128.0;

// What a light's picture gives a point, by the way from the light to it, unit length: a profile, how bright its fitting
// is that way as a share of what one alike all round would be; a pattern, how much of a spot's light comes through it
// there, by the level whose texels are as broad as the pixel. 1 for a light with neither.
float LightPicture(Light light, vec3 way, vec3 renderPosition)
{
	uint picture = uint(light.lamp.w);
	if ((kFitsLights & kFitsShapes) == 0u || picture == 0u)
		return 1.0;
	vec3 axis = light.directionType.xyz;
	vec3 at = vec3(dot(way, light.along.xyz), dot(way, cross(light.along.xyz, axis)), dot(way, axis));
	if (!LightIsSpot(light.directionType.w))
	{
		float around = length(at.xy) > kLeastProfileSine ? atan(at.y, at.x) / kTwoPi : 0.0;
		float down = acos(clamp(at.z, -1.0, 1.0)) / kPi;
		return textureLod(
		           sampler2D(materialTextures[nonuniformEXT(picture)], materialSampler),
		           vec2(around + 0.5 / kProfileSide, (down * (kProfileSide - 1.0) + 0.5) / kProfileSide), 0.0)
		    .r;
	}
	if (at.z <= light.cone.z)
		return 0.0;
	float breadth = 2.0 * light.cone.w / light.cone.z;
	float texels = float(textureSize(sampler2D(materialTextures[nonuniformEXT(picture)], edgeSampler), 0).x);
	float pixel = length(renderPosition) * frame.environment.y;
	float texel = breadth * at.z * distance(light.positionRange.xyz, renderPosition) / texels;
	return textureLod(
	           sampler2D(materialTextures[nonuniformEXT(picture)], edgeSampler),
	           vec2(0.5) + vec2(at.x, -at.y) / (at.z * breadth), log2(max(pixel / texel, 1.0)))
	    .r;
}

// The outline a point sees of a light with a shape.
LightOutline OutlineSeen(Light light, vec3 renderPosition)
{
	return OutlineOf(
	    ShapeOf(light), light.positionRange.xyz - renderPosition, light.directionType.xyz,
	    light.along.xyz, light.along.w, light.lamp.z);
}

// How bright a light with a shape is seen to be from a point, in nits for each candela: none of a panel from behind.
float ShapeBrightness(Light light, LightOutline outline, vec3 renderPosition)
{
	if (ShapeOf(light) == kShapePanel && dot(outline.middle, light.directionType.xyz) >= 0.0)
		return 0.0;
	float distanceSquared = dot(outline.middle, outline.middle);
	vec3 way = -outline.middle * inversesqrt(max(distanceSquared, 1e-12));
	return RangeWindow(distanceSquared, light.positionRange.w) *
	       SpotAttenuation(light.directionType.xyz, way, light.cone) * LightPicture(light, way, renderPosition) /
	       outline.area;
}

// Where a local light reaches a point from, and the share of it that does: inverse square inside its
// range, windowed to zero at it, and for a spot shaped by its cone. Of a light with a shape, where it comes from on
// the whole, and all that comes from there.
struct LightArrival
{
	vec3 direction;
	float attenuation;
};

LightArrival ArrivalOf(Light light, vec3 renderPosition)
{
	vec3 toLight = light.positionRange.xyz - renderPosition;
	float distanceSquared = dot(toLight, toLight);
	vec3 direction = toLight * inversesqrt(max(distanceSquared, 1e-12));
	if (ShapeOf(light) != kShapeNone)
	{
		LightOutline outline = OutlineSeen(light, renderPosition);
		vec3 sum = OutlineShare(outline, mat3(1.0), direction).xyz;
		float share = length(sum);
		return LightArrival(
		    share > 0.0 ? sum / share : direction,
		    ShapeBrightness(light, outline, renderPosition) * kPi * share);
	}
	return LightArrival(
	    direction, RangeAttenuation(distanceSquared, light.positionRange.w) *
	                   SpotAttenuation(light.directionType.xyz, -direction, light.cone) *
	                   LightPicture(light, -direction, renderPosition));
}

// How far short of a local light its ray ends, in metres, so what the light stands in, a lamp's glass or
// the head of a small floodlight, does not shadow it. A best guess at a lamp's breadth: a wider housing
// has its light stand outside it, and what comes this near a light casts nothing.
const float kLampRadius = 0.25;

#endif
