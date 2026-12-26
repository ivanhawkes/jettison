// What the soft shadows' passes read of the frames before (shadow_rays.frag, shadow_history.frag): the history
// at a pixel's surface where it was last frame, its mean share of the light and how many frames are in it.
// A program that includes this includes frame.glsl, soft_shadows.glsl and view.glsl first, and asks only in a
// frame before which the last left a history. Built with LAMP for the passes of a lamp's shadow, whose history is
// of the lamp each pixel had then, and is read for no other.

#ifndef JETTISON_SHADOW_HISTORY_GLSL
#define JETTISON_SHADOW_HISTORY_GLSL

layout(set = 1, binding = 0) uniform sampler2D sceneDepth;
layout(set = 1, binding = 1) uniform sampler2D sceneMotion;

// x: the mean, of kWholeShadowLight; y: the frames and the surface's depth (PackShadowAge).
layout(set = 1, binding = 2) uniform usampler2D shadowHistory;
#ifdef LAMP
layout(set = 1, binding = 6) uniform sampler2D lastLamps;
#endif

// How much a surface's depth changes from a pixel to the next, across and down, as a share of it, on the side it
// changes less: a plane's reversed depth is a plane on the screen.
float DepthSlope(ivec2 pixel, float depth)
{
	ivec2 last = ivec2(frame.clusterTile.zw) - 1;
	float left = texelFetch(sceneDepth, max(pixel - ivec2(1, 0), ivec2(0)), 0).r;
	float right = texelFetch(sceneDepth, min(pixel + ivec2(1, 0), last), 0).r;
	float above = texelFetch(sceneDepth, max(pixel - ivec2(0, 1), ivec2(0)), 0).r;
	float below = texelFetch(sceneDepth, min(pixel + ivec2(0, 1), last), 0).r;
	return (min(abs(left - depth), abs(right - depth)) + min(abs(above - depth), abs(below - depth))) / depth;
}

// x: the mean, y: the frames, none where there is no history of the surface: it was off the screen or behind
// something. Each texel says what it was of: beside an edge, the frames' samples fall on either side of it in
// turn, and one thing's shadow taken for another's would trail after the edge as it moves. offset is how far from
// the pixel's middle it is asked for, and lamp the number of the lamp whose shadow it is, 0 for the sun's.
vec2 LastShadow(ivec2 pixel, float depth, vec2 offset, uint lamp)
{
	vec4 motion = texelFetch(sceneMotion, pixel, 0);
	if (motion.w <= 0.0)
		return vec2(0.0);
	ivec2 size = ivec2(frame.clusterTile.zw);
	vec2 at = vec2(pixel) + 0.5 + offset - motion.xy;
	ivec2 texel = ivec2(floor(at));
	if (any(lessThan(texel, ivec2(0))) || any(greaterThanEqual(texel, size)))
		return vec2(0.0);
	float lastDepth = ViewDepthOfReversed(depth, frame.clusterDepth.x) * motion.z;
	float slope = DepthSlope(pixel, depth);

	// Between texels as a straight line has it, of those of the surface; or, where none is, of any about them.
	vec2 sum = vec2(0.0);
	float weights = 0.0;
	for (int pass = 0; pass < 2 && weights == 0.0; ++pass)
		for (int index = 0; index < 9; ++index)
		{
			ivec2 tap = texel + ivec2(index % 3, index / 3) - 1;
			vec2 share = max(1.0 - abs(vec2(tap) + 0.5 - at), 0.0);
			float weight = pass == 0 ? share.x * share.y : 1.0;
			if (weight == 0.0 || any(lessThan(tap, ivec2(0))) || any(greaterThanEqual(tap, size)))
				continue;
			uvec2 history = texelFetch(shadowHistory, tap, 0).xy;
			if (history.y == 0u || !SameSurface(lastDepth, ShadowAgeDepth(history.y), slope))
				continue;
#ifdef LAMP
			if (LampNumber(texelFetch(lastLamps, tap, 0)) != lamp)
				continue;
#endif
			sum += vec2(float(history.x) / kWholeShadowLight, ShadowAge(history.y)) * weight;
			weights += weight;
		}
	if (weights == 0.0)
		return vec2(0.0);
	sum /= weights;
	return vec2(sum.x, min(sum.y, MostShadowFrames(motion.xy)));
}

#endif
