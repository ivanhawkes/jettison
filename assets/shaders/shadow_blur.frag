#version 450
#extension GL_GOOGLE_include_directive : require

#include "frame.glsl"
#include "soft_shadows.glsl"
#include "view.glsl"

// Soft shadows' last pass (docs/rendering.md, "Soft shadows"), across and then down: the mask the lit programs
// shade by. What noise a young history has is blurred, no wider than the shadow's edge is and among pixels of
// the same surface; an old one is left as it is, so a still shadow is as wide as the light makes it and no wider.
// Built with LAMP as shadow_blur_lamp, for a lamp's, which is not blurred with another lamp's beside it.
layout(set = 1, binding = 0) uniform usampler2D shadowHistory;
layout(set = 1, binding = 1) uniform sampler2D sceneDepth;
layout(set = 1, binding = 2) uniform sampler2D sceneNormals;
layout(set = 1, binding = 3) uniform sampler2D shadowTiles;

// What the pass across left, which the pass down blurs.
layout(set = 1, binding = 4) uniform sampler2D shadowAcross;
#ifdef LAMP
layout(set = 1, binding = 5) uniform sampler2D shadowLamps;
#endif

// post.parameters, xy: where in a pixel its sample is; z: 1 in the pass down, 0 in the one across; w: the widest
// radius, in pixels, 0 for as wide as the edge asks.
#include "post_pass.glsl"

layout(location = 0) out float outLight;

// The least radius, in pixels, that reaches a neighbour.
const float kLeastBlur = 0.5;

// How far off a surface's plane a neighbour may be, in pixels' breadths there, and how far its normal may lean,
// by the cosine, before it counts less, and from which it is another surface's.
const float kPlanePixels = 2.0;
const float kSameNormal = 0.95;
const float kOtherNormal = 0.8;

vec3 PointAt(ivec2 pixel, float depth)
{
	return ViewPointAtDepth(
	    vec2(pixel) + post.parameters.xy, frame.clusterTile.zw,
	    vec2(frame.projection[0][0], frame.projection[1][1]),
	    ViewDepthOfReversed(depth, frame.clusterDepth.x));
}

float LightAt(ivec2 pixel)
{
	return post.parameters.z != 0.0 ? texelFetch(shadowAcross, pixel, 0).x
	                                : float(texelFetch(shadowHistory, pixel, 0).x) / kWholeShadowLight;
}

vec3 NormalAt(ivec2 pixel)
{
	return normalize(texelFetch(sceneNormals, pixel, 0).xyz * 2.0 - 1.0);
}

// The widest of the edges in the tiles about the pixel, in pixels: a mean with a tile that has none would be
// narrower than any.
float EdgeAbout(vec2 at)
{
	ivec2 last = textureSize(shadowTiles, 0) - 1;
	ivec2 first = ivec2(floor(at / float(kShadowTile) - 0.5));
	float widest = 0.0;
	for (int index = 0; index < 4; ++index)
		widest = max(
		    widest,
		    texelFetch(shadowTiles, clamp(first + ivec2(index & 1, index >> 1), ivec2(0), last), 0).w);
	return widest * kMostShadowBlur;
}

void main()
{
	ivec2 pixel = ivec2(gl_FragCoord.xy);
	outLight = LightAt(pixel);
	float depth = texelFetch(sceneDepth, pixel, 0).r;
	if (depth <= 0.0)
		return;
#ifdef LAMP
	uint lamp = LampNumber(texelFetch(shadowLamps, pixel, 0));
	if (lamp == 0u)
		return;
#endif
	uvec2 history = texelFetch(shadowHistory, pixel, 0).xy;
	float edge = EdgeAbout(gl_FragCoord.xy);
	float radius = ShadowBlurRadius(edge, float(history.x) / kWholeShadowLight, ShadowAge(history.y));
#ifdef LAMP
	radius = max(radius, edge * kSettledBlur);
#endif
	if (post.parameters.w > 0.0)
		radius = min(radius, post.parameters.w);
	if (radius < kLeastBlur)
		return;
	vec3 point = PointAt(pixel, depth);
	vec3 normal = NormalAt(pixel);
	float reach = length(point) * frame.environment.y * kPlanePixels;
	vec2 along = post.parameters.z != 0.0 ? vec2(0.0, 1.0) : vec2(1.0, 0.0);
	along *= radius / float(kShadowBlurTaps);
	ivec2 last = ivec2(frame.clusterTile.zw) - 1;
	float sum = 0.0;
	float weights = 0.0;
	for (int tap = -kShadowBlurTaps; tap <= kShadowBlurTaps; ++tap)
	{
		ivec2 at = clamp(ivec2(floor(gl_FragCoord.xy + along * float(tap))), ivec2(0), last);
		float there = texelFetch(sceneDepth, at, 0).r;
		if (there <= 0.0)
			continue;
#ifdef LAMP
		if (LampNumber(texelFetch(shadowLamps, at, 0)) != lamp)
			continue;
#endif
		float off = abs(dot(PointAt(at, there) - point, normal)) / reach;
		float weight = ShadowBlurWeight(tap) * clamp(1.0 - off, 0.0, 1.0) *
		               smoothstep(kOtherNormal, kSameNormal, dot(NormalAt(at), normal));
		sum += LightAt(at) * weight;
		weights += weight;
	}
	outLight = sum / weights;
}
