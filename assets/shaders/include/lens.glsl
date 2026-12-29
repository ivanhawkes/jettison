// A pixel's circle of confusion, of what is opaque and what is laid over it (docs/rendering-effects.md, "Depth of
// field"). A pass that includes it names its images sceneDepth and lensLayers first.

#ifndef JETTISON_LENS_GLSL
#define JETTISON_LENS_GLSL

#include "frame.glsl"
#include "post.glsl"

vec3 LensOf(float focus, float fNumber)
{
	return DofLens(fNumber, focus, frame.projection[1][1], frame.clusterTile.w);
}

float CircleAt(ivec2 pixel, vec3 lens)
{
	vec4 layer = texelFetch(lensLayers, pixel, 0);
	return DofLayeredCircle(
	    texelFetch(sceneDepth, pixel, 0).r, layer.x, layer.y, frame.clusterDepth.x, lens);
}

#endif
