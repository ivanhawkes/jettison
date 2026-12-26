// The plane of the triangle a pixel's surface is, from the prepass's depths about it: for the passes that trace from
// what the prepass left (ssao.frag, shadow_rays.frag), whose normals are the vertices', which may lean from it.
// Needs frame.glsl and view.glsl, and sceneDepth declared before it.

#ifndef JETTISON_SURFACE_PLANE_GLSL
#define JETTISON_SURFACE_PLANE_GLSL

// The least cosine between a pixel's normal and the plane its neighbours lie in for that plane to be its
// triangle's: past it the neighbours are other surfaces, as about a thin strut.
const float kLeastPlaneCosine = 0.5;

// Where the sample of a pixel is in view space, exactly, or off the frame's edge or over the sky,
// straight past the pixel p is in, whose depth is given, so it is no neighbour in its plane. within is where in
// a pixel the frame samples it.
vec3 SampleAt(ivec2 pixel, float pastDepth, vec2 within)
{
	ivec2 size = ivec2(frame.clusterTile.zw);
	bool inside = all(greaterThanEqual(pixel, ivec2(0))) && all(lessThan(pixel, size));
	float depth = inside ? texelFetch(sceneDepth, pixel, 0).r : 0.0;
	return ViewPointAtDepth(
	    vec2(pixel) + within, frame.clusterTile.zw,
	    vec2(frame.projection[0][0], frame.projection[1][1]),
	    ViewDepthOfReversed(max(depth, pastDepth), frame.clusterDepth.x));
}

// The way the surface runs from a pixel along one axis of the frame: to whichever neighbour lies
// nearer the plane of its normal.
vec3 AlongSurface(ivec2 pixel, ivec2 axis, vec3 p, vec3 n, float depth, vec2 within)
{
	// Twice as far off as the pixel is.
	float pastDepth = 0.5 * depth;
	vec3 after = normalize(SampleAt(pixel + axis, pastDepth, within) - p);
	vec3 before = normalize(p - SampleAt(pixel - axis, pastDepth, within));
	return abs(dot(after, n)) < abs(dot(before, n)) ? after : before;
}

// The triangle's own normal in view space, of the surface at p with the vertices' normal n, or n where its
// neighbours are not of it.
vec3 TriangleNormal(ivec2 pixel, vec3 p, vec3 n, float depth, vec2 within)
{
	vec3 face = cross(
	    AlongSurface(pixel, ivec2(1, 0), p, n, depth, within),
	    AlongSurface(pixel, ivec2(0, 1), p, n, depth, within));
	face *= dot(face, n) < 0.0 ? -1.0 : 1.0;
	return dot(face, n) > kLeastPlaneCosine * length(face) ? normalize(face) : n;
}

#endif
