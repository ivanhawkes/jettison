#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require
#ifdef RAY_QUERY
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
#extension GL_EXT_ray_query : require
#endif

// A far picture's surface (picture.glsl), lit as any other.
#include "draw.glsl"
#include "fade_in.glsl"
#include "frame.glsl"
#include "material.glsl"
#include "motion.glsl"
#ifdef RAY_QUERY
#include "vertex_streams.glsl"
#include "rays.glsl"
#endif
#include "lighting.glsl"
#include "picture.glsl"
#include "through.glsl"

// The prepass's: a square's depth is not its picture's, so it is by this that it knows where it is what is seen.
layout(set = 0, binding = 34) uniform sampler2D objectIds;

// It lays no depth and marks no stencil, so what is hidden goes before the shader runs, though it discards.
layout(early_fragment_tests) in;
layout(location = 0) out vec4 outColor;

void main()
{
	Seen seen;
	if (texelFetch(objectIds, ivec2(gl_FragCoord.xy), 0).r != float(fragObject) || FadedOut(fragFade) ||
	    !SeePicture(seen))
		discard;
	vec3 normal = seen.normal;
	vec4 leaf = MaterialParameter(kPictureLeaf);
#ifdef RAY_QUERY
	raySurface = RaySurface(normal, normal, fragStray, 0.0);
	readsShadowMasks = true;
#endif
	Lobes lobes = NoLobes();
	vec3 sunlight = vec3(1.0);
	if (seen.leaf)
	{
		float front;
		sunlight += SunThrough(normal, seen.at, frame.sunDirection.xyz, leaf.z, front);
		lobes.dielectricF0 *= front;
		lobes.dielectricF90 *= front;
		leafThrough = kLeafLetsThrough;
		leafOfTree = true;
	}
	Surface surface = Surface(seen.colour.rgb, 0.0, seen.leaf ? leaf.x : leaf.y);
	outColor = vec4(
	    ShadeSurfaceSunlit(surface, lobes, normal, seen.at, sunlight, SurfaceAmbientAccess()), 1.0);
}
