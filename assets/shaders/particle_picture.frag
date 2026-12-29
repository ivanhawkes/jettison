#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require
#ifdef RAY_QUERY
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
#extension GL_EXT_ray_query : require
#endif

// A particle's picture (docs/rendering-effects.md, "Particles with pictures"): the two frames of its sheet it is
// between, mixed, lit by the way its surface faces and blended as particle.frag's dots are. Drawn after the opaque
// pass, whose depth it fades by.

#include "draw.glsl"
#include "frame.glsl"
#include "hazed.glsl"
#include "particles.glsl"
#include "particle_sheet.glsl"

// The draw's material offset is its emitter's index: the material's own is the emitter's.
#define HITS_ALONE
#include "material.glsl"
#include "particle_heat.glsl"
#include "puff_light.glsl"

layout(std430, set = 0, binding = 14) readonly buffer EmitterList
{
	Emitter emitters[];
};

// The opaque surfaces' depth, as the opaque pass left it.
layout(set = 0, binding = 22) uniform sampler2D sceneDepth;

layout(location = 0) in vec2 fragWithin;
layout(location = 1) flat in vec2 fragExtent;
layout(location = 2) flat in vec4 fragColor;
layout(location = 3) in vec3 fragRenderPosition;
layout(location = 4) flat in vec3 fragAcross;
layout(location = 5) flat in vec3 fragUp;
layout(location = 6) flat in uvec2 fragFrames;
layout(location = 7) flat in vec2 fragShare;
layout(location = 8) flat in vec3 fragEven;
layout(location = 9) flat in mat3 fragLean;
// The veil before it (hazed.glsl), taken once for the whole of it: the light it adds, and what it lets through.
layout(location = 12) flat in vec3 fragVeilLight;
layout(location = 13) flat in vec3 fragVeilThrough;

#ifdef LENS_LAYER
#include "lens_layer.glsl"
#else
layout(location = 0, index = 0) out vec4 outColor;
layout(location = 0, index = 1) out vec4 outThrough;
#endif

// How wide a part of a puff is lit at a pixel of it, of its radius, where its light is worked out at each.
const float kPixelPuffShare = 0.25;

// What a place in the picture shows, each part by how much of it there is there, so that frames and levels mix
// without a fringe.
struct PictureTexel
{
	vec3 glow;
	float heat;
	vec3 covered;
	float cover;
	vec3 normal;
};

vec4 SheetTexel(uint word, vec4 sheet, uint cell, float framesAPixel)
{
	uint image = word & kMaterialIndexMask;
	vec2 frameTexels =
	    vec2(textureSize(sampler2D(materialTextures[image], edgeSampler), 0)) / vec2(sheet.x, sheet.y);
	float level =
	    SheetLevel(min(frameTexels.x, frameTexels.y), framesAPixel, MaterialWordMinLod(word));
	return textureLod(
	    sampler2D(materialTextures[image], edgeSampler),
	    SheetCoordinate(sheet, cell, fragWithin, frameTexels, level), level);
}

// The mask's glow is kept as its square root: a step of one in 255 of a bright fire's light shows as blocks on a
// dark sky.
PictureTexel ReadPicture(uint maskWord, uint colorWord, vec4 sheet, uint cell, float framesAPixel)
{
	vec4 tint = vec4(1.0);
	if ((colorWord & kMaterialIndexMask) != kWhiteTexture)
		tint = SheetTexel(colorWord, sheet, cell, framesAPixel);
	vec2 facing = vec2(2.0 * fragWithin.x - 1.0, 1.0 - 2.0 * fragWithin.y);
	float glow = tint.a;
	float heat = tint.a;
	float cover = tint.a;
	if ((maskWord & kMaterialIndexMask) != kWhiteTexture)
	{
		vec4 mask = SheetTexel(maskWord, sheet, cell, framesAPixel);
		facing = 2.0 * mask.rg - 1.0;
		glow *= mask.b * mask.b;
		heat *= mask.b;
		cover *= mask.a;
	}
	PictureTexel texel;
	texel.glow = tint.rgb * glow;
	texel.heat = heat;
	texel.covered = tint.rgb * cover;
	texel.cover = cover;
	texel.normal = vec3(facing, sqrt(max(1.0 - dot(facing, facing), 0.0))) * cover;
	return texel;
}

void main()
{
	Emitter emitter = emitters[draw.materialOffset];
	uint material = emitter.picture.y;
	vec4 sheet = MaterialParameterOf(material, kParticleSheet);
	uint maskWord = MaterialTextureWordOf(material, kParticleMaskTexture);
	uint colorWord = MaterialTextureWordOf(material, kParticleColorTexture);
	float framesAPixel = max(length(dFdx(fragWithin)), length(dFdy(fragWithin)));
	PictureTexel texel = ReadPicture(maskWord, colorWord, sheet, fragFrames.x, framesAPixel);
	if (fragShare.x > 0.0 && fragFrames.y != fragFrames.x)
	{
		PictureTexel next = ReadPicture(maskWord, colorWord, sheet, fragFrames.y, framesAPixel);
		texel.glow = mix(texel.glow, next.glow, fragShare.x);
		texel.heat = mix(texel.heat, next.heat, fragShare.x);
		texel.covered = mix(texel.covered, next.covered, fragShare.x);
		texel.cover = mix(texel.cover, next.cover, fragShare.x);
		texel.normal = mix(texel.normal, next.normal, fragShare.x);
	}

	if (MaterialParameterOf(material, kParticleHeat).y != 0.0)
		texel.glow =
		    mix(HeatLight(material, kParticleHeats, texel.heat),
		        HeatLight(material, kParticleHeats + kParticleHeatSteps, texel.heat), fragShare.y);

	float nearPlane = frame.clusterDepth.x;
	float surface = texelFetch(sceneDepth, ivec2(gl_FragCoord.xy), 0).r;
	float shown = ParticleSoftFade(
	    ViewDepthOfReversed(surface, nearPlane) - ViewDepthOfReversed(gl_FragCoord.z, nearPlane),
	    emitter.layering.y);
	float cover = fragColor.a * texel.cover * shown;
	vec3 light = Exposed(fragColor.rgb * texel.glow) * shown;
	if (kHazed)
		light *= fragVeilThrough;
#ifdef LENS_LAYER
	LayLens(gl_FragCoord.z, light, cover);
#else
	float laid = emitter.layering.z != 0.0 ? PassingLight(light) : LaidOver(light);
	if (emitter.albedo.a != 0.0 && cover > 0.0)
	{
		PuffLight puff = PuffLight(fragEven, fragLean);
		if (emitter.picture.w != 0u)
			puff = PuffLightAt(
			    fragRenderPosition, fragExtent.x * kPixelPuffShare,
			    ClusterAt(
			        gl_FragCoord.xy, ViewDepth(fragRenderPosition), frame.clusterTile.xy,
			        frame.clusterDepth.x, frame.clusterDepth.y),
			    1u);
		vec3 normal = texel.normal / texel.cover;
		// Out of the picture towards the camera, whichever way round a mirrored one has it.
		vec3 outwards = cross(fragAcross, fragUp);
		outwards *= -sign(dot(outwards, fragRenderPosition));
		vec3 scattered = emitter.albedo.rgb * texel.covered *
		                 Exposed(PuffRadiance(
		                     puff, fragAcross * normal.x + fragUp * normal.y +
		                               outwards * normal.z)) *
		                 (fragColor.a * shown);
		if (kHazed)
			scattered *= fragVeilThrough;
		light += scattered;
		laid += LaidOver(scattered);
	}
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
