// What rays are traced against (docs/rendering.md, "Ray tracing"): the first of descriptor set 2's
// bindings, which every program that traces includes, rays.glsl's hits or not; and a light's shadow by a
// ray, which the lit programs' RAY_QUERY variants take, the sun's in place of the cascades
// (lighting.glsl). A program that includes this enables GL_EXT_ray_query.
//
// Kept out of the GLSL that also compiles as C++, which has no rays.

#ifndef JETTISON_RAY_SCENE_GLSL
#define JETTISON_RAY_SCENE_GLSL

layout(set = 2, binding = 0) uniform accelerationStructureEXT rayScene;

// A ray's end where nothing nearer ends it, past anything the structure holds.
const float kFarthestRay = 1.0e9;

// Every instance's mask has these bits.
const uint kEveryInstance = 0xffu;

// The end of a ray towards the sun, past every body.
const float kNoEnd = 3.0e38;

// The bodies that may stand between a light and what is within the ray-tracing range, which are not in
// the structure: each one's centre in render space, and its radius in w. Never empty: a radius of 0
// shadows nothing.
layout(std430, set = 2, binding = 5) readonly buffer RayBodies
{
	vec4 rayBodies[];
};

// Whether anything stands within so many metres of a point in render space towards a light, whose
// direction is unit length: a body, or an instance hit from either side, as the cascades draw both, by
// one ray that ends at the first it meets. The point and the light are both outside every body, so one
// stands between them only where the way passes its middle.
bool LightBlocked(vec3 origin, vec3 toLight, float end)
{
	for (uint body = 0u; body < uint(rayBodies.length()); ++body)
	{
		vec3 toBody = rayBodies[body].xyz - origin;
		float along = dot(toBody, toLight);
		if (along > 0.0 && along < end && length(toBody - toLight * along) < rayBodies[body].w)
			return true;
	}
	rayQueryEXT query;
	rayQueryInitializeEXT(
	    query, rayScene, gl_RayFlagsOpaqueEXT | gl_RayFlagsTerminateOnFirstHitEXT, kEveryInstance,
	    origin, 0.0, toLight, min(end, kFarthestRay));
	while (rayQueryProceedEXT(query))
	{
	}
	return rayQueryGetIntersectionTypeEXT(query, true) != gl_RayQueryCommittedIntersectionNoneEXT;
}

#endif
