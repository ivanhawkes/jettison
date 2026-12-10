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

#endif
