// The light on a puff of smoke, by the way its surface faces (docs/rendering-effects.md, "Particles with
// pictures"), worked out once for the puff, from its vertices, or at each pixel. For any stage. Needs frame.glsl.

#ifndef JETTISON_PUFF_LIGHT_GLSL
#define JETTISON_PUFF_LIGHT_GLSL

#include "brdf.glsl"
#include "light_reach.glsl"

// The light a white puff sends on, in nits: its mean over all the ways its surface can face, and by colour, along each
// of the world's axes, half of how much more it is on a surface that faces it (PuffRadiance).
struct PuffLight
{
	vec3 even;
	mat3 lean;
};

// A light's cosine on a surface, over its sphere of facings, is a quarter in the mean and a half more towards the
// light: what is past that is not smooth, and a puff's light is.
const float kPuffEven = 0.25;
const float kPuffLean = 0.5 * 0.5;

// The points a puff's shadow is the mean of, a tetrahedron's corners half way out from its middle, so that a big one
// does not go dark at once as its middle passes a shadow's edge.
const uint kPuffShadowPoints = 4u;
const vec3 kPuffShadowOffsets[kPuffShadowPoints] = vec3[kPuffShadowPoints](
    vec3(0.289, 0.289, 0.289), vec3(0.289, -0.289, -0.289), vec3(-0.289, 0.289, -0.289),
    vec3(-0.289, -0.289, 0.289));

void AddPuffLight(inout PuffLight light, vec3 radiance, vec3 direction)
{
	light.even += radiance * (kPuffEven / kPi);
	light.lean += outerProduct(radiance * (kPuffLean / kPi), direction);
}

// A local light's on a puff of a radius, before its shadow. One within it lights it from all round, and by the mean
// over the puff of how near it is, or a lamp's own middle would light it without end.
void AddLocalLight(inout PuffLight puff, Light light, vec3 at, float radius, vec3 lit)
{
	vec3 toLight = light.positionRange.xyz - at;
	float away = length(toLight);
	vec3 direction = toLight / max(away, 1.0e-6);
	float attenuation;
	if (ShapeOf(light) != kShapeNone)
	{
		// As bright as itself at the most, however near.
		LightArrival arrival = ArrivalOf(light, at);
		direction = arrival.direction;
		attenuation = arrival.attenuation;
	}
	else
		attenuation = RangeAttenuation(max(away * away, radius * radius / 3.0), light.positionRange.w) *
		              SpotAttenuation(light.directionType.xyz, -direction, light.cone) *
		              LightPicture(light, -direction, at);
	AddPuffLight(
	    puff, light.colorCandelas.rgb * (light.colorCandelas.a * attenuation * lit),
	    direction * min(away / max(radius, 1.0e-6), 1.0));
}

// The light on a puff of a radius about a point in render space, by the lights of the cluster given, its shadows the
// mean of so many of its points.
PuffLight PuffLightAt(vec3 at, float radius, uint cluster, uint points)
{
	PuffLight puff = PuffLight(vec3(0.0), mat3(0.0));
	Surroundings around;
	around.shelter = ShelterAt(at, true);
	around.laid = false;
	for (uint axis = 0u; axis < 3u; ++axis)
	{
		vec3 way = vec3(axis == 0u, axis == 1u, axis == 2u);
		around.probes = ProbesAt(at, vec3(0.0), way, -way);
		vec3 towards = SurroundingIrradiance(around, way, 0.0);
		around.probes.facing = around.probes.mirrored;
		vec3 from = SurroundingIrradiance(around, -way, 0.0);
		puff.even += (towards + from) / 6.0;
		puff.lean[axis] = 0.25 * (towards - from);
	}
	if (frame.sunDirection.w != 0.0)
	{
		vec3 toSun = frame.sunDirection.xyz;
		vec3 lit = vec3(0.0);
		for (uint point = 0u; point < points; ++point)
		{
			vec3 from = points == 1u ? at : at + kPuffShadowOffsets[point] * radius;
			float reaches = SunShadow(from, toSun, ViewDepth(from));
			lit += reaches * paneTint;
		}
		lit *= SunPastHills(at);
		AddPuffLight(puff, frame.sunColorLux.rgb * (frame.sunColorLux.a * lit / float(points)), toSun);
	}
	if (cluster >= kClusterCount)
		return puff;
	uvec2 entry = clusterLights[cluster];
	uint count = ClusterLightCount(entry);
#ifdef RAY_QUERY
	ShadowedLights shadowed = NoShadowedLights();
#endif
	for (uint index = 0u; index < count; ++index)
	{
		uint light = ClusterLight(entry, index);
#ifdef RAY_QUERY
		light = SortLight(light, at, vec3(0.0), shadowed);
		if (light == kNoLight)
			continue;
#endif
		AddLocalLight(puff, lights[light], at, radius, vec3(1.0));
	}
#ifdef RAY_QUERY
	for (uint index = 0u; index < shadowed.count; ++index)
	{
		Light light = lights[shadowed.light[index]];
		vec3 lit = vec3(0.0);
		for (uint point = 0u; point < points; ++point)
		{
			float reaches = LocalShadow(
			    points == 1u ? at : at + kPuffShadowOffsets[point] * radius, vec3(0.0), light, 0.0);
			lit += reaches * paneTint;
		}
		AddLocalLight(puff, light, at, radius, lit / float(points));
	}
#endif
	return puff;
}

// What of it the camera sees on a surface that faces a way: a square of that mean, so that the side away from a lamp
// comes to black by degrees. A straight line passes it, and is cut off at an edge where a compressed normal's
// blocks show.
vec3 PuffRadiance(PuffLight light, vec3 normal)
{
	vec3 even = max(light.even, vec3(1.0e-9));
	vec3 leaning = (light.lean[0] * light.lean[0] + light.lean[1] * light.lean[1] + light.lean[2] * light.lean[2]) /
	               (3.0 * even * even);
	vec3 towards = max(1.0 + light.lean * normal / even, vec3(0.0));
	return even * towards * towards / (1.0 + leaning);
}

#endif
