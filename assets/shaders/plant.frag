#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require
#ifdef RAY_QUERY
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
#extension GL_EXT_ray_query : require
#endif

// A plant's surface (docs/rendering.md, "Plants"), of a mesh material's colour and roughness: of the ground's colour at
// its root and as much of it above as its kind takes, dark where those round it keep the light from it, and lit through
// when the sun is behind it.
#include "draw.glsl"
#include "frame.glsl"
#include "material.glsl"
#ifdef RAY_QUERY
#include "vertex_streams.glsl"
#include "rays.glsl"
#endif
#include "lighting.glsl"
#include "through.glsl"

// mesh.program.yaml's.
const uint kBaseColor = 0u;
const uint kMetallicRoughness = 2u;

layout(location = 0) in vec4 fragGround;
#ifdef RAY_QUERY
layout(location = 1) in vec2 fragRayLeave;
#endif
layout(location = 2) in vec3 fragNormal;
layout(location = 3) in vec3 fragRenderPosition;
layout(location = 4) in vec4 fragPlant;

layout(location = 0) out vec4 outColor;

// The share of the light that comes down to a plant's root among others, and how far up it all does.
const float kRootLight = 0.3;
const float kOpenHeight = 0.8;

// How much of what a leaf by itself mirrors is seen, those round it standing in the way of the rest.
const float kLeafMirrors = 0.3;

void main()
{
	vec3 colour = mix(MaterialParameter(kBaseColor).rgb, fragGround.rgb, fragGround.a);
	vec3 normal = normalize(fragNormal);
	float open = mix(mix(kRootLight, 1.0, smoothstep(0.0, kOpenHeight, fragPlant.x)), 1.0, fragPlant.z);
#ifdef RAY_QUERY
	LeaveSurface(fragRenderPosition, fragNormal, fragRayLeave);
	readsShadowMasks = true;
#endif

	float front;
	vec3 sunlight = vec3(open) * (1.0 + SunThrough(
	                                        normal, fragRenderPosition, frame.sunDirection.xyz,
	                                        fragPlant.y * fragPlant.x, front));

	Surface surface = Surface(colour, 0.0, clamp(MaterialParameter(kMetallicRoughness).y, 0.0, 1.0));
	Lobes lobes = NoLobes();
	float mirrors = mix(kLeafMirrors, 1.0, fragPlant.z);
	lobes.dielectricF0 *= mirrors;
	lobes.dielectricF90 *= mirrors;
	leafThrough = kLeafLetsThrough;
	outColor = vec4(
	    ShadeSurfaceSunlit(
	        surface, lobes, normal, fragRenderPosition, sunlight, SurfaceAmbientAccess() * open * fragPlant.w),
	    1.0);
}
