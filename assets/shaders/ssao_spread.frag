#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_control_flow_attributes : require

#include "frame.glsl"
#include "post.glsl"

// The ambient access of one pixel in each two by two (ssao.frag's HALF_SIZE) spread over them all. Built with HALF_SIZE, as
// ssao_half_blur, it is first the mean of the texels about each, five by five with the outermost at half, so that each of
// their four by four turns counts once. Then each pixel's is out of the four of those about it, by how near it is to them.
// Both weigh a texel by how near its surface lies to the plane of the one it is for (post.glsl's AoSpreadWeight), so the
// occlusion keeps to its own.
layout(set = 1, binding = 1) uniform sampler2D sceneDepth;
layout(set = 1, binding = 2) uniform sampler2D sceneNormals;
layout(set = 1, binding = 3) uniform usampler2D seenAccess;

layout(location = 0) in vec2 fragUv;
#ifdef HALF_SIZE
layout(location = 0) out uint outSeen;
const int kAcross = 5;
#else
layout(location = 0) out float outAccess;
const int kAcross = 2;
#endif

// Where a pixel's centre is seen at a metre's depth.
vec3 WayTo(ivec2 pixel)
{
	return ViewPointAtDepth(
	    vec2(pixel) + 0.5, frame.clusterTile.zw, vec2(frame.projection[0][0], frame.projection[1][1]), 1.0);
}

// The access at a pixel's surface, out of the texels from the first on, or 1 where they are all of the sky. between is how far the
// pixel is from the first of two to the second.
float AccessAmong(ivec2 pixel, float viewDepth, ivec2 first, vec2 between)
{
	vec3 n = normalize(texelFetch(sceneNormals, pixel, 0).xyz * 2.0 - 1.0);

	// How far along the normal a metre's depth goes, at the pixel and more for each pixel across and down from it: times a
	// surface's depth, how far off it is from the camera's own plane.
	vec3 way = WayTo(pixel);
	float along = dot(n, way);
	vec2 more = vec2(dot(n, WayTo(pixel + ivec2(1, 0)) - way), dot(n, WayTo(pixel + ivec2(0, 1)) - way));
	float breadth = viewDepth * frame.environment.y;
	ivec2 last = textureSize(seenAccess, 0) - 1;
	float sum = 0.0;
	float weights = 0.0;
	[[unroll]] for (int y = 0; y < kAcross; ++y)
		[[unroll]] for (int x = 0; x < kAcross; ++x)
		{
			ivec2 at = clamp(first + ivec2(x, y), ivec2(0), last);
			uint seen = texelFetch(seenAccess, at, 0).r;
			vec2 from = vec2(at * 2 + AoSeenPixel(seen) - pixel);
			float off = AoSeenDepth(seen) * (along + dot(more, from)) - viewDepth * along;

			// The sky has no surface.
			float weight = seen == 0u ? 0.0 : AoSpreadWeight(off / breadth);
#ifdef HALF_SIZE
			vec2 share = 1.0 - 0.5 * vec2(equal(abs(ivec2(x, y) - kAcross / 2), ivec2(kAcross / 2)));
#else
			vec2 share = mix(1.0 - between, between, vec2(x, y));
#endif
			weight *= share.x * share.y;
			sum += AoSeenAccess(seen) * weight;
			weights += weight;
		}
	return weights > 0.0 ? sum / weights : 1.0;
}

void main()
{
	ivec2 place = ivec2(gl_FragCoord.xy);
#ifdef HALF_SIZE
	uint own = texelFetch(seenAccess, place, 0).r;
	ivec2 pixel = place * 2 + AoSeenPixel(own);
	float viewDepth = AoSeenDepth(own);
	outSeen = own == 0u ? 0u : AoSeen(AccessAmong(pixel, viewDepth, place - 2, vec2(0.0)), viewDepth, own & 3u);
#else
	float depth = texelFetch(sceneDepth, place, 0).r;
	outAccess = 1.0;
	if (depth <= 0.0)
		return;

	// The four are on both sides of the pixel, or at one side of every edge it would have none of its own surface.
	vec2 middle = (vec2(place) + 0.5) * 0.5 - 0.5;
	outAccess =
	    AccessAmong(place, ViewDepthOfReversed(depth, frame.clusterDepth.x), ivec2(floor(middle)), fract(middle));
#endif
}
