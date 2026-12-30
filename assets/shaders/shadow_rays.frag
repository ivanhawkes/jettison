#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_ray_query : require
#define HITS_ALONE
#define MATERIAL_TEXTURE_SET 3

#include "frame.glsl"
#ifdef LAMP
#include "light_list.glsl"
#include "ray_start.glsl"
#endif
#include "rays.glsl"
#include "shadows.glsl"
#include "soft_shadows.glsl"
#include "view.glsl"
#include "shadow_history.glsl"
#ifdef LAMP
#include "surface_plane.glsl"
#endif

// Soft shadows (docs/rendering.md, "Soft shadows"), the first of five passes: from each pixel's opaque surface,
// as the depth prepass left it, one ray to a place in the sun's disc, another each frame. The share of the
// light the ray lets through, and how wide the shadow's edge is there, as a share of the widest blur. And what the
// next pass holds the ray against, found here since it is quick a pixel at a time and slow a tile at a time: the
// history where the ray starts, its mean and its frames, as a share of the most.
//
// Built with LAMP as shadow_rays_lamp, for a lamp's shadow: to a place in the lamp, seen as a disc, that sends the
// pixel's surface the most light of those that cast and have a size (docs/rendering.md, "Soft shadows by a lamp").
//
// shortcut: hair and skin, which take the sun by their own shadows, are traced from too, and hair to a lamp, the
// prepass not saying what a pixel is of; mark them there if a head filling the view costs more than its shadows are
// worth.
layout(set = 1, binding = 3) uniform sampler2D sceneNormals;
#ifdef LAMP
// y: what a ray's start is worked out by (ray_start.glsl's PackLeave).
layout(set = 1, binding = 4) uniform sampler2D sceneObjects;
#endif

// post.parameters, xy: where in a pixel its sample is; z: the frame's place in the rays' turn; w: 1 where the last
// frame left a history.
#include "post_pass.glsl"

layout(location = 0) out vec4 outRay;
#ifdef LAMP
// The lamp the ray is to, and how soft its shadow is to be (PackLamp).
layout(location = 1) out vec4 outLamp;

// The strongest lamp on a surface, by its index in the light list, or kNoLight; and what it and the next send there.
// By the surface alone, never the camera, so nothing changes as that moves.
struct StrongestLamp
{
	uint light;
	float sends;
	float next;
};

StrongestLamp FindLamp(vec3 position, vec3 normal, float viewDepth)
{
	StrongestLamp strongest = StrongestLamp(kNoLight, 0.0, 0.0);
	uint cluster = ClusterAt(
	    gl_FragCoord.xy, viewDepth, frame.clusterTile.xy, frame.clusterDepth.x, frame.clusterDepth.y);
	if (cluster >= kClusterCount)
		return strongest;
	uvec2 entry = clusterLights[cluster];
	uint count = ClusterLightCount(entry);
	for (uint index = 0u; index < count; ++index)
	{
		uint at = ClusterLight(entry, index);
		Light light = lights[at];
		if (light.lamp.x <= 0.0)
			continue;
		LightArrival arrival = ArrivalOf(light, position);
		float sends = light.colorCandelas.a * arrival.attenuation * dot(normal, arrival.direction);
		if (sends > strongest.sends)
			strongest = StrongestLamp(at, sends, strongest.sends);
		else
			strongest.next = max(strongest.next, sends);
	}
	return strongest;
}
#endif

void main()
{
	ivec2 pixel = ivec2(gl_FragCoord.xy);
	outRay = vec4(1.0, 0.0, 0.0, 0.0);
#ifdef LAMP
	outLamp = vec4(0.0);
#endif
	float depth = texelFetch(sceneDepth, pixel, 0).r;
	if (depth <= 0.0)
		return;
#ifndef LAMP
	if (post.parameters.w != 0.0)
		outRay.zw = LastShadow(pixel, depth, post.parameters.xy - 0.5, 0u) / vec2(1.0, kStillShadowFrames);
#endif
	float viewDepth = ViewDepthOfReversed(depth, frame.clusterDepth.x);
	vec3 at = ViewPointAtDepth(
	    vec2(pixel) + post.parameters.xy, frame.clusterTile.zw,
	    vec2(frame.projection[0][0], frame.projection[1][1]), viewDepth);
	float away = length(at);
	if (away >= kShadowRayRange)
		return;
	vec4 surface = texelFetch(sceneNormals, pixel, 0);
	mat3 toRender = transpose(mat3(frame.view));
	vec3 viewNormal = normalize(surface.xyz * 2.0 - 1.0);
	vec3 normal = toRender * viewNormal;
	vec3 origin = toRender * at;
#ifdef LAMP
	StrongestLamp strongest = FindLamp(origin, normal, viewDepth);
	if (strongest.light == kNoLight)
		return;
	Light light = lights[strongest.light];

	// As the lit programs' hard ray starts and ends (light_reach.glsl's LocalRay).
	vec3 toLight = light.positionRange.xyz - origin;
	float lampDistance = length(toLight);
	if (lampDistance <= kLampRadius)
		return;
	vec2 leave = UnpackLeave(texelFetch(sceneObjects, pixel, 0).y);
	float height = 1.0;
	if (leave.y > kLeastPackedBulge)
		height = dot(
		    TriangleNormal(pixel, at, viewNormal, depth, post.parameters.xy),
		    mat3(frame.view) * (toLight / lampDistance));
	origin += normal * RayLift(leave.x, leave.y, height, away, frame.environment.z);
	toLight = light.positionRange.xyz - origin;
	lampDistance = length(toLight);
	float end = lampDistance - kLampRadius;
	if (end <= 0.0)
		return;
	toLight /= lampDistance;
	float angularRadius = atan(light.lamp.x / lampDistance);
	uint lamp = uint(light.lamp.y);
	outLamp = PackLamp(lamp, LampSoftness(strongest.sends, strongest.next));
	if (post.parameters.w != 0.0)
		outRay.zw =
		    LastShadow(pixel, depth, post.parameters.xy - 0.5, lamp) / vec2(1.0, kStillShadowFrames);
#else
	vec3 toLight = frame.sunDirection.xyz;
	if (dot(normal, toLight) < kLeastHorizon)
	{
		outRay.x = 0.0;
		return;
	}
	origin += normal * surface.a;
	float angularRadius = frame.sunDisc.y;
	float end = kNoEnd;
#endif
	vec2 place = DiscPlace(int(post.parameters.z), PixelShares(pixel.x, pixel.y));
	vec3 way = TowardsDisc(toLight, place, angularRadius);
#ifdef LAMP
	// A tube or a panel by the places on it.
	if (ShapeOf(light) >= kShapeTube)
	{
		LightOutline outline = OutlineSeen(light, origin);
		vec2 square = SquarePlace(place);
		way = outline.middle + outline.across * square.x + outline.up * square.y;
		end = length(way) - kLampRadius;
		if (end <= 0.0)
			return;
		way /= end + kLampRadius;
	}
#endif

	// A body is far beyond where the widest blur begins.
	RayHit hit;
	hit.distance = kFarthestRay;
	bool stopped = BodyBlocks(origin, way, end);
	if (!stopped)
		stopped = TraceRay(
		    origin, way, 0.0, min(end, kFarthestRay), gl_RayFlagsTerminateOnFirstHitEXT, kEveryInstance,
		    ShadowBreadth(origin), 0.0, hit);
	outRay.x = mix(stopped ? 0.0 : cameThrough, 1.0, ShadowCascadeBlend(away, kShadowRayRange));
	float reach = hit.distance;
#ifdef LAMP
	reach = LampReach(min(reach, end), lampDistance, kLampRadius);
#endif
	if (stopped)
		outRay.y = PenumbraPixels(reach, angularRadius, away, frame.environment.y) / kMostShadowBlur;
}
