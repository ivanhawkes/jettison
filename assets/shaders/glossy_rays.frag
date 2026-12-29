#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_ray_query : require
#define HITS_ALONE
#define MATERIAL_TEXTURE_SET 3
#define RAY_QUERY
#define REFLECTIONS
#define GLOSSY_RAYS

#include "frame.glsl"
#include "material.glsl"
#include "normal_map.glsl"
#include "vertex_streams.glsl"
#include "rays.glsl"
#include "lighting.glsl"
#include "soft_shadows.glsl"
#include "view.glsl"

// Glossy reflections' first pass (docs/rendering.md, "Glossy reflections"): from the pixels the opaque pass marked, or
// one of each few of them, another each frame, a ray by another way in the surface's lobe, lit where it meets the scene
// as a sharp reflection's is. In a pass of its own and not in the lit programs, which cost four times as much with the
// tracing in them, even where no ray is traced.
layout(set = 1, binding = 0) uniform sampler2D sceneDepth;
layout(set = 1, binding = 1) uniform usampler2D glossyPixels;
#include "surface_plane.glsl"

// post.parameters, xy: where in a pixel its sample is.
#include "post_pass.glsl"

// x: the light the ray met (PackLight), of what the surface's own lobe lets by, without its reflectance; y: how far
// what it met is seen to stand behind the surface (ReachShare), as a float's bits, 0 for no ray.
layout(location = 0) out uvec2 outRay;

float TurnTo(ivec2 pixel, vec3 normal)
{
	uvec2 there = texelFetch(glossyPixels, min(pixel, ivec2(frame.clusterTile.zw) - 1), 0).xy;
	vec3 other = PixelNormal(there);
	return there.y != 0u && dot(other, normal) > kOtherGlossyNormal ? length(other - normal) : 0.0;
}

void main()
{
	outRay = uvec2(0u);
	int turn = int(frame.glossy.x);
	int side = int(frame.glossy.z);
	ivec2 pixel = ivec2(gl_FragCoord.xy) * side + TurnOfRay(turn, side);
	if (any(greaterThanEqual(pixel, ivec2(frame.clusterTile.zw))))
		return;
	uvec2 marked = texelFetch(glossyPixels, pixel, 0).xy;
	if (marked.y == 0u)
		return;
	float depth = texelFetch(sceneDepth, pixel, 0).r;
	vec3 inView = ViewPointAtDepth(
	    vec2(pixel) + post.parameters.xy, frame.clusterTile.zw,
	    vec2(frame.projection[0][0], frame.projection[1][1]),
	    ViewDepthOfReversed(depth, frame.clusterDepth.x));
	mat3 toRender = transpose(mat3(frame.view));
	vec3 at = toRender * inView;
	float away = length(at);
	vec3 toViewer = -at / away;
	vec3 normal = PixelNormal(marked);
	float lobe = PixelLobe(marked);
	float roughness = PixelRoughness(marked);
	float nDotV = clamp(dot(normal, toViewer), 0.0001, 1.0);

	int index = turn / (side * side);
	vec3 reflected =
	    reflect(-toViewer, LobeNormal(normal, toViewer, lobe * lobe, DiscPlace(index, LobeShares(pixel.x, pixel.y))));

	// What the split sum's reflectance has of the lobe's own shadowing is taken out of the ray's.
	vec2 scaleBias = textureLod(brdfLut, vec2(nDotV, lobe), 0.0).rg;
	float worth = LobeWeight(dot(normal, reflected), nDotV, lobe * lobe) / (scaleBias.x + scaleBias.y);
	if (worth <= 0.0)
	{
		outRay.y = floatBitsToUint(kMostReachShare);
		return;
	}

	// A bent normal may send the reflection into the triangle it leaves: it is turned back up out of it.
	vec3 face = toRender * TriangleNormal(
	                           pixel, inView, mat3(frame.view) * normal, depth, post.parameters.xy);
	vec3 way = normalize(reflected - 2.0 * min(dot(reflected, face), 0.0) * face);
	vec3 direction = way;
	vec3 origin = at + normal * PixelLift(marked);
	float turns = max(TurnTo(pixel + ivec2(1, 0), normal), TurnTo(pixel + ivec2(0, 1), normal));

	// The part of the lobe the rays are not spread over, a ray takes in by its breadth, as a sharp one does.
	float breadth = roughness * roughness * mix(1.0, kLobeRayBreadth, PixelLobeShare(marked));
	lobeMiddle = reflect(-toViewer, normal);
	lobeBreadth = lobe * lobe;
	RayHit hit;
	vec3 mirrored;
	float reach = kMirroredFar;
	if (TraceReflection(at, origin, way, hit) && !BodyBefore(origin, way, hit.distance))
	{
		reach = min(hit.distance, kMirroredFar);
		float spread = frame.environment.y + 2.0 * turns + breadth;
		mirrored = HitRadiance(origin, way, hit, away * frame.environment.y + spread * hit.distance);
		if (kHazed)
			mirrored = Veiled(VeilAlong(origin, way, hit.distance, kNoBody), mirrored);
	}
	else
	{
		mirrored = PrefilteredRadiance(direction, sqrt(breadth));
		if (kHazed)
			mirrored = Veiled(VeilOfSky(origin, direction), mirrored);
	}
	outRay = uvec2(
	    PackLight(Exposed(mirrored * worth)),
	    floatBitsToUint(max(
	        ReachShare(MirroredBehind(reach, away, frame.environment.y, turns), away), kLeastReachShare)));
}
