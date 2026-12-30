#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_QUERY
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_ray_query : require
#define HITS_ALONE
#define MATERIAL_TEXTURE_SET 3
#endif

#include "canopy_map.glsl"
#include "frame.glsl"
#include "post.glsl"
#ifdef RAY_QUERY
#include "rays.glsl"
#endif

// Ambient occlusion (docs/rendering-effects.md, "Ambient occlusion"): the share of the ambient light that
// reaches each pixel's opaque surface, from the depth prepass's depth and normals,
// before the opaque pass shades. Scalable Ambient Obscurance's estimator (post.glsl) over a spiral of
// samples a view-space radius across, turned a pixel's own way in a 4 x 4 pattern that the blur after
// it takes out. Built with RAY_QUERY as ssao_rays, by a few rays as long as the radius in the samples'
// place, spread over the same pattern, but under trees. With HALF_SIZE, as ssao_half and ssao_half_rays, it
// is of one pixel in each two by two, for ssao_spread.frag to spread over them all.
layout(set = 1, binding = 0) uniform sampler2D sceneDepth;
layout(set = 1, binding = 1) uniform sampler2D sceneNormals;
#ifdef RAY_QUERY
layout(set = 1, binding = 2) uniform sampler2D sceneObjects;

// The lifts of the still things the GPU chose (still_things.comp), whose object IDs go on from the CPU's draws'.
layout(std430, set = 0, binding = 36) readonly buffer StillLifts
{
	uint firstStill;
	float stillLiftAMetre;
	float stillLifts[];
};
#include "surface_plane.glsl"
#endif

// post.parameters, x: the radius in metres, y: the intensity, z: the view depth past which nothing
// is occluded. post.more, xy, for the rays: where in a pixel the frame samples it.
#include "post_pass.glsl"

layout(location = 0) in vec2 fragUv;
#ifdef HALF_SIZE
// post.glsl's AoSeen, or 0 for the sky.
layout(location = 0) out uint outSeen;
#else
layout(location = 0) out float outAccess;
#endif

// In all below, pixel is the surface's, and place the texel drawn, whose turn in the 4 x 4 pattern it has.

#ifdef RAY_QUERY
// The sum of the obscurance along the pixel's rays, each to the nearest thing within the radius, from
// either side of it: one that starts inside something, where two surfaces meet closer than it starts off
// its own, is kept in by it.
float RaysObscurance(ivec2 pixel, ivec2 place, float depth, vec3 n, float radius)
{
	vec3 p = SampleAt(pixel, depth, post.more.xy);

	// The triangle's own plane, which the vertices' normals may lean from: a ray into it would hit the
	// surface it leaves, so it is turned back up out of it.
	vec3 face = TriangleNormal(pixel, p, n, depth, post.more.xy);

	// Off the surface by what the triangles traced may stray from those drawn. A draw past the IDs is
	// not traced, and a pixel's breadth clears the rest.
	uint drawn = uint(texelFetch(sceneObjects, pixel, 0).r) & kDrawBits;
	vec2 lift = drawn == 0u          ? vec2(0.0, frame.environment.y)
	            : drawn > firstStill ? vec2(stillLifts[drawn - 1u - firstStill], stillLiftAMetre)
	                                 : rayInstances[drawn - 1u].lift;
	mat3 toRender = transpose(mat3(frame.view));
	vec3 origin = toRender * (p + face * (lift.x + length(p) * lift.y));
	float sum = 0.0;
	for (int ray = 0; ray < kAoRays; ++ray)
	{
		vec3 direction = AoAboutNormal(AoRayDirection(ray, place.x, place.y), n);
		direction -= 2.0 * min(dot(direction, face), 0.0) * face;
		float counts;
		float distance = TraceOccluder(
		    origin, toRender * direction, radius, radius * kAoNearEnough,
		    uint(AoPixelOrder(place.x, place.y)), uint(ray), counts);
		if (distance >= 0.0)
			sum += counts * AoRayObscurance(distance, radius);
	}
	return sum;
}

#endif

vec3 ViewAt(ivec2 pixel, float depth)
{
	return ViewPositionAt(
	    vec2(pixel), depth, frame.clusterTile.zw,
	    vec2(frame.projection[0][0], frame.projection[1][1]), frame.clusterDepth.x);
}

// The sum of the obscurance of the pixel's samples of the screen.
float ScreenObscurance(ivec2 pixel, ivec2 place, float depth, vec3 n, float radius, float screenRadius)
{
	vec3 p = ViewAt(pixel, depth);
	float angle = AoPixelAngle(place.x, place.y);
	ivec2 last = ivec2(frame.clusterTile.zw) - 1;
	float sum = 0.0;
	for (int index = 0; index < kAoSamples; ++index)
	{
		vec3 spiral = AoSpiralSample(index, angle);
		ivec2 at = pixel + ivec2(spiral.xy * (spiral.z * screenRadius));
		if (any(lessThan(at, ivec2(0))) || any(greaterThan(at, last)))
			continue;
		float sampleDepth = texelFetch(sceneDepth, at, 0).r;
		if (sampleDepth <= 0.0)
			continue;
		sum += ObscuranceSample(p, n, ViewAt(at, sampleDepth), radius);
	}
	return sum;
}

// The leaves over a place, a metre over a metre, from which some of its pixels and at which all of them are under trees:
// pixel by pixel in between, which the blur evens out. The canopy itself says what stands far off there (light_reach.glsl's
// ShelterAt), so they are occluded by the screen's samples, and by what is within so many metres; and a ray among leaves
// crosses the bounds of hundreds, and costs several times what it does in the open.
const float kTreesFrom = 0.3;
const float kTreesWhole = 1.5;
const float kTreesReach = 0.6;

bool UnderTrees(ivec2 pixel, ivec2 place, float depth)
{
	if (!HasCanopy())
		return false;
	vec3 at = transpose(mat3(frame.view)) * ViewAt(pixel, depth);
	float share = smoothstep(kTreesFrom, kTreesWhole, CanopyAt(at.xz).r);
	return share > (float(AoPixelOrder(place.x, place.y)) + 0.5) / float(kAoPattern);
}

#ifdef RAY_QUERY
// Whether a pixel's draw is an everyday plant's, which every other ray passes by: its leaves shade one another by the screen's samples,
// at the same radius.
bool PassedBy(ivec2 pixel)
{
	uint drawn = uint(texelFetch(sceneObjects, pixel, 0).r) & kDrawBits;
	return drawn != 0u && drawn <= firstStill && (rayInstances[drawn - 1u].flags & kRayPassedBy) != 0u;
}
#endif

// The access of the surface at a depth in a pixel.
float AccessAt(ivec2 pixel, ivec2 place, float depth)
{
	float radius = post.parameters.x;
	float viewDepth = ViewDepthOfReversed(depth, frame.clusterDepth.x);
	float screenRadius =
	    ScreenRadius(radius, viewDepth, frame.clusterTile.w, frame.projection[1][1]);
	// Under a few pixels across the samples would land on the pixel itself; and far off, a station's
	// corners are not what the eye picks out.
	if (screenRadius < 3.0 || viewDepth > post.parameters.z)
		return 1.0;
	vec3 n = normalize(texelFetch(sceneNormals, pixel, 0).xyz * 2.0 - 1.0);
	bool underTrees = UnderTrees(pixel, place, depth);
	float intensity = post.parameters.y;
	if (underTrees)
	{
		// What the samples add up to goes by one over the radius: a corner is as dark by either.
		float nearer = kTreesReach / radius;
		screenRadius *= nearer;
		intensity *= nearer;
		radius = kTreesReach;
	}
	float access;
#ifdef RAY_QUERY
	if (!underTrees && !PassedBy(pixel))
		access = AmbientAccessByRays(RaysObscurance(pixel, place, depth, n, radius), intensity);
	else
#endif
		access = AmbientAccess(
		    ScreenObscurance(pixel, place, depth, n, radius, screenRadius), float(kAoSamples), radius, intensity);
	// Faded out over the last fifth of its reach, so its end is not a line across the frame.
	float fade = clamp((post.parameters.z - viewDepth) / (0.2 * post.parameters.z), 0.0, 1.0);
	return mix(1.0, access, fade);
}

void main()
{
	ivec2 place = ivec2(gl_FragCoord.xy);
#ifdef HALF_SIZE
	// The nearest of the four and the furthest by turns, as probe_light.frag has it: of two surfaces that meet there each
	// has a place near by.
	bool nearest = ((place.x + place.y) & 1) == 0;
	ivec2 last = ivec2(frame.clusterTile.zw) - 1;
	ivec2 pixel = place * 2;
	float depth = 0.0;
	uint picked = 0u;
	for (int index = 0; index < 4; ++index)
	{
		ivec2 at = min(place * 2 + ivec2(index & 1, index >> 1), last);
		float here = texelFetch(sceneDepth, at, 0).r;
		if (here > 0.0 && (depth == 0.0 || (nearest ? here > depth : here < depth)))
		{
			depth = here;
			pixel = at;
			picked = uint(index);
		}
	}
	outSeen = 0u;
	if (depth > 0.0)
		outSeen = AoSeen(
		    AccessAt(pixel, place, depth), ViewDepthOfReversed(depth, frame.clusterDepth.x), picked);
#else
	float depth = texelFetch(sceneDepth, place, 0).r;
	// The sky is at the far end of the reversed range.
	outAccess = depth > 0.0 ? AccessAt(place, place, depth) : 1.0;
#endif
}
