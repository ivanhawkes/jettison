#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_ray_query : require
#define HITS_ALONE
#define MATERIAL_TEXTURE_SET 3

#include "frame.glsl"
#include "rays.glsl"
#include "shadows.glsl"
#include "soft_shadows.glsl"
#include "view.glsl"
#include "shadow_history.glsl"

// Soft shadows (docs/rendering.md, "Soft shadows"), the first of five passes: from each pixel's opaque surface,
// as the depth prepass left it, one ray to a place in the sun's disc, another each frame. The share of the
// light the ray lets through, and how wide the shadow's edge is there, as a share of the widest blur. And what the
// next pass holds the ray against, found here since it is quick a pixel at a time and slow a tile at a time: the
// history where the ray starts, its mean and its frames, as a share of the most.
//
// shortcut: hair and skin, which take the sun by their own shadows, are traced from too, the prepass not
// saying what a pixel is of; mark them there if a head filling the view costs more than its shadows are worth.
layout(set = 1, binding = 3) uniform sampler2D sceneNormals;

// post.parameters, xy: where in a pixel its sample is; z: the frame's place in the rays' turn; w: 1 where the last
// frame left a history.
#include "post_pass.glsl"

layout(location = 0) out vec4 outRay;

void main()
{
	ivec2 pixel = ivec2(gl_FragCoord.xy);
	outRay = vec4(1.0, 0.0, 0.0, 0.0);
	float depth = texelFetch(sceneDepth, pixel, 0).r;
	if (depth <= 0.0)
		return;
	if (post.parameters.w != 0.0)
		outRay.zw = LastShadow(pixel, depth, post.parameters.xy - 0.5) / vec2(1.0, kStillShadowFrames);
	vec3 at = ViewPointAtDepth(
	    vec2(pixel) + post.parameters.xy, frame.clusterTile.zw,
	    vec2(frame.projection[0][0], frame.projection[1][1]),
	    ViewDepthOfReversed(depth, frame.clusterDepth.x));
	float away = length(at);
	if (away >= kShadowRayRange)
		return;
	vec4 surface = texelFetch(sceneNormals, pixel, 0);
	mat3 toRender = transpose(mat3(frame.view));
	vec3 normal = toRender * normalize(surface.xyz * 2.0 - 1.0);
	vec3 toSun = frame.sunDirection.xyz;
	if (dot(normal, toSun) < kLeastHorizon)
	{
		outRay.x = 0.0;
		return;
	}
	vec3 origin = toRender * at + normal * surface.a;
	vec3 way = TowardsDisc(
	    toSun, DiscPlace(int(post.parameters.z), PixelShares(pixel.x, pixel.y)), frame.sunDisc.y);

	// A body is far beyond where the widest blur begins.
	RayHit hit;
	hit.distance = kFarthestRay;
	bool stopped = BodyBlocks(origin, way, kNoEnd);
	if (!stopped)
		stopped = TraceRay(
		    origin, way, 0.0, kFarthestRay, gl_RayFlagsTerminateOnFirstHitEXT, ShadowBreadth(origin), 0.0,
		    hit);
	outRay.x = mix(stopped ? 0.0 : cameThrough, 1.0, ShadowCascadeBlend(away, kShadowRayRange));
	if (stopped)
		outRay.y =
		    PenumbraPixels(hit.distance, frame.sunDisc.y, away, frame.environment.y) / kMostShadowBlur;
}
