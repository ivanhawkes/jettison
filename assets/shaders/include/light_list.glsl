// The frame's local lights by cluster (docs/rendering.md, "Clustered lights"), and how each reaches a point: for
// the lit programs (lighting.glsl), puffs of smoke (puff_light.glsl) and the soft shadows' rays to a lamp
// (shadow_rays.frag). Needs frame.glsl.

#ifndef JETTISON_LIGHT_LIST_GLSL
#define JETTISON_LIGHT_LIST_GLSL

#include "clusters.glsl"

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

// Where a local light reaches a point from, and the share of it that does: inverse square inside its
// range, windowed to zero at it, and for a spot shaped by its cone.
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
	return LightArrival(
	    direction, RangeAttenuation(distanceSquared, light.positionRange.w) *
	                   SpotAttenuation(light.directionType.xyz, -direction, light.cone));
}

// How far short of a local light its ray ends, in metres, so what the light stands in, a lamp's glass or
// the head of a small floodlight, does not shadow it. A best guess at a lamp's breadth: a wider housing
// has its light stand outside it, and what comes this near a light casts nothing.
const float kLampRadius = 0.25;

#endif
