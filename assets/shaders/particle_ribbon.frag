#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require
#ifdef RAY_QUERY
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
#extension GL_EXT_ray_query : require
#endif

// A ribbon's light and cover (docs/rendering-effects.md, "Ribbons"): fading from its middle line to its sides as a particle's dot
// does, or by its picture, laid along it again and again; lit, and blended with what is behind it, as particle.frag has a dot.
// Drawn after the opaque pass, whose depth it fades by.

#include "draw.glsl"
#include "frame.glsl"
#include "hazed.glsl"
#include "lighting.glsl"
#include "particles.glsl"
#include "particle_sheet.glsl"

// The draw's material offset is its emitter's index: the material's own is the emitter's.
#define HITS_ALONE
#include "material.glsl"

layout(std430, set = 0, binding = 14) readonly buffer EmitterList
{
	Emitter emitters[];
};

// The opaque surfaces' depth, as the opaque pass left it.
layout(set = 0, binding = 22) uniform sampler2D sceneDepth;

layout(location = 0) in vec2 fragAlong;
layout(location = 1) in vec4 fragColor;
layout(location = 2) in vec3 fragRenderPosition;
layout(location = 3) in vec3 fragVeilLight;
layout(location = 4) in vec3 fragVeilThrough;

#ifdef LENS_LAYER
#include "lens_layer.glsl"
#else
layout(location = 0, index = 0) out vec4 outColor;
layout(location = 0, index = 1) out vec4 outThrough;
#endif

vec4 PictureTexel(uint word)
{
	// The picture's top is towards the emitter.
	vec2 at = vec2(0.5 + 0.5 * fragAlong.x, -fragAlong.y);
	return textureClampARB(
	    sampler2D(materialTextures[word & kMaterialIndexMask], materialSampler), at, MaterialWordMinLod(word));
}

void main()
{
	Emitter emitter = emitters[draw.materialOffset];
	vec3 tint = vec3(1.0);
	float glow;
	float cover;
	if (emitter.picture.w != 0u)
	{
		// The empty slots hold white, which changes nothing; of a mask alone, the picture is its own.
		vec4 color = PictureTexel(MaterialTextureWordOf(emitter.picture.y, kParticleColorTexture));
		vec4 mask = PictureTexel(MaterialTextureWordOf(emitter.picture.y, kParticleMaskTexture));
		tint = color.rgb;
		glow = color.a * mask.b * mask.b;
		cover = color.a * mask.a;
	}
	else
	{
		float edge = max(1.0 - fragAlong.x * fragAlong.x, 0.0);
		glow = edge * edge;
		cover = glow;
	}
	float nearPlane = frame.clusterDepth.x;
	float surface = texelFetch(sceneDepth, ivec2(gl_FragCoord.xy), 0).r;
	float shown = ParticleSoftFade(
	    ViewDepthOfReversed(surface, nearPlane) - ViewDepthOfReversed(gl_FragCoord.z, nearPlane),
	    emitter.layering.y);
	cover *= fragColor.a * shown;
	vec3 light = Exposed(fragColor.rgb * tint * (glow * shown));
#ifdef LENS_LAYER
	LayLens(gl_FragCoord.z, light, cover);
#else
	if (emitter.albedo.a != 0.0 && cover > 0.0)
		light += emitter.albedo.rgb * tint * ShadeVolume(fragRenderPosition) * cover;
	if (kHazed)
		light = light * fragVeilThrough + Exposed(fragVeilLight) * cover;
	outColor = vec4(light, LaidOver(light));
	outThrough = vec4(vec3(1.0 - cover), 1.0);
#endif
}
