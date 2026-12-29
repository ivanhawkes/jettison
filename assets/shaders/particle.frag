#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_QUERY
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_ray_query : require
#endif

// A particle's light and cover (docs/rendering-effects.md, "Particles"): a disc, or a capsule along its
// streak, fading as (1 - r^2)^2 from its middle line to its edge. It adds its colour and, when its
// emitter has an albedo, the light it scatters, lit through the one lighting include as a small
// Lambertian sphere (ShadeVolume); and it lets through what it does not hide of what is behind it,
// the second output, which BlendMode::Transmissive multiplies what is there by. Its SOFT variant
// (particle_soft), drawn in a transparent pass of its own after the opaque one, fades it where it
// nears the opaque surface behind it, by the depth that pass left. Its LIGHT_ALONE variant
// (particle_light, with SOFT) is for one that adds light and neither hides nor scatters any, drawn over the
// frame temporal anti-aliasing has resolved (Renderer::RecordParticleLight). Its LENS_LAYER variant is lens_layer.glsl's.

#include "draw.glsl"
#include "frame.glsl"
#include "hazed.glsl"
#ifdef LIGHT_ALONE
#include "view.glsl"
#else
#include "lighting.glsl"
#endif
#include "particles.glsl"

layout(std430, set = 0, binding = 14) readonly buffer EmitterList
{
	Emitter emitters[];
};

#ifdef SOFT
// The opaque surfaces' depth, as the opaque pass left it.
layout(set = 0, binding = 22) uniform sampler2D sceneDepth;
#endif

layout(location = 0) in vec2 fragLocal;
layout(location = 1) flat in vec2 fragExtent;
layout(location = 2) flat in vec4 fragColor;
layout(location = 3) in vec3 fragRenderPosition;
// The veil before it (hazed.glsl), taken once for the whole of it: the light it adds, and what it lets through.
layout(location = 12) flat in vec3 fragVeilLight;
layout(location = 13) flat in vec3 fragVeilThrough;

#ifdef LENS_LAYER
#include "lens_layer.glsl"
#else
layout(location = 0, index = 0) out vec4 outColor;
layout(location = 0, index = 1) out vec4 outThrough;
#endif

void main()
{
	// The distance from its middle line, its streak from its head back.
	float along = fragLocal.x - clamp(fragLocal.x, -fragExtent.y, 0.0);
	// Past the edge it is nothing, which adds nothing and hides nothing; a discard would want the
	// device's demote-to-helper feature, for no saving a particle's few pixels would show.
	float r2 = (along * along + fragLocal.y * fragLocal.y) / (fragExtent.x * fragExtent.x);
	float edge = max(1.0 - r2, 0.0);
	float falloff = edge * edge;
	Emitter emitter = emitters[draw.materialOffset];
#ifdef SOFT
	float nearPlane = frame.clusterDepth.x;
	float surface = texelFetch(sceneDepth, ivec2(gl_FragCoord.xy), 0).r;
	falloff *= ParticleSoftFade(
	    ViewDepthOfReversed(surface, nearPlane) - ViewDepthOfReversed(gl_FragCoord.z, nearPlane),
	    emitter.layering.y);
#endif
	float cover = fragColor.a * falloff;
	vec3 light = Exposed(fragColor.rgb) * falloff;
	if (kHazed)
		light *= fragVeilThrough;
	float laid = emitter.layering.z != 0.0 ? PassingLight(light) : LaidOver(light);
#ifdef LENS_LAYER
	// What it scatters is as much as it covers.
	LayLens(gl_FragCoord.z, light, cover);
#else
#ifndef LIGHT_ALONE
	if (emitter.albedo.a != 0.0)
	{
		vec3 scattered = emitter.albedo.rgb * ShadeVolume(fragRenderPosition) * cover;
		if (kHazed)
			scattered *= fragVeilThrough;
		light += scattered;
		laid += LaidOver(scattered);
	}
#endif
	if (kHazed)
	{
		vec3 haze = Exposed(fragVeilLight) * cover;
		light += haze;
		laid += LaidOver(haze);
	}
	outColor = vec4(light, laid);
	outThrough = vec4(vec3(1.0 - cover), 1.0);
#endif
}
