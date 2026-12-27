// A pixel's view-space position from its depth, as the projection (Render::ReversedInfinitePerspective)
// puts it: a point at view depth d at a reversed, infinite depth near / d, and its x and y on the screen
// at the projection's scale over d. The cluster grid and the post passes both reconstruct through it.
//
// It is written in the subset of GLSL that GLM also compiles as C++, as clusters.glsl is: no
// swizzles, no out parameters, no struct constructors, float literals with an f suffix.

#ifndef JETTISON_VIEW_GLSL
#define JETTISON_VIEW_GLSL

// Inline in C++, where clusters.glsl and post.glsl bring these into one library's namespace from two
// files (Clusters.cpp, PostProcess.cpp); GLSL reserves the word.
#ifdef __cplusplus
#define JETTISON_VIEW_INLINE inline
#else
#define JETTISON_VIEW_INLINE
#endif

// The largest colour the frame and its history hold, in the display's whites: under a half float's largest, so
// nothing they add up is infinite.
const float kMostRadiance = 30000.0f;

// The view depth of a reversed, infinite depth.
JETTISON_VIEW_INLINE float ViewDepthOfReversed(float depth, float nearPlane)
{
	return nearPlane / max(depth, 1e-30f);
}

// The view-space point on the ray through a framebuffer position, at a view depth. The projection
// scale is the projection matrix's [0][0] and [1][1]: clip x is scale.x times view x, clip w is the
// depth, and [1][1] is negative because Vulkan's framebuffer y runs down.
JETTISON_VIEW_INLINE vec3 ViewPointAtDepth(vec2 pixel, vec2 viewport, vec2 projectionScale, float depth)
{
	float ndcX = 2.0f * pixel.x / viewport.x - 1.0f;
	float ndcY = 2.0f * pixel.y / viewport.y - 1.0f;
	return vec3(ndcX * depth / projectionScale.x, ndcY * depth / projectionScale.y, -depth);
}

// The frame's colour has in its alpha what temporal anti-aliasing cannot see in the depths (temporal.glsl):
// up to 1 for a surface showing its own colour; below 0, by as much as it is behind the surface in metres,
// for one that shows more of a mirrored thing; and over 1 by the brightness a transparent draw, which has no
// motion of its own, has laid over what is behind it, which it adds.
JETTISON_VIEW_INLINE float LaidOver(vec3 light)
{
	return 0.25f * light.x + 0.5f * light.y + 0.25f * light.z;
}

// What a passing particle, a spark, writes there of its own light, not of what it scatters: so many times over that
// light merely laid, though in layer over layer of hair, comes to less. It is somewhere else by the next frame, so
// averaged it would go faint. The mark is for one with glass or smoke before it, which has to be drawn before those
// and so before the resolve; any other is drawn after it (Renderer::TakeOutParticleLight).
const float kPassingMark = 64.0f;
JETTISON_VIEW_INLINE float PassingLight(vec3 light)
{
	return LaidOver(light) * kPassingMark;
}

// How far behind a surface what it mirrors is seen to stand, away metres from the camera: as far as it is
// before a flat one, and nearer behind a round one, by the mirror equation. turn is how far the normal
// turns over the pixel, in radians, and pixelAngle the angle of the pixel.
//
// shortcut: a hollow mirror is taken for a round one, whose image is elsewhere; upgrade with the turn's sign
// where a scene has one.
JETTISON_VIEW_INLINE float MirroredBehind(float reach, float away, float pixelAngle, float turn)
{
	float breadth = max(away * pixelAngle, 1e-12f);
	return reach * breadth / (breadth + 2.0f * turn * reach);
}

#endif
