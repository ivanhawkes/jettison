#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

// A particle that is a volume (docs/rendering-effects.md, "Flames with depth"): the light and the cover of the heats
// along the pixel's ray through it, as far as the opaque surface there, so that what stands in a flame is
// before some of it and behind the rest. It gives light and takes none.

#include "draw.glsl"
#include "frame.glsl"
#include "hazed.glsl"
#include "motion.glsl"
#include "particles.glsl"
#include "particle_sheet.glsl"
#include "particle_volume.glsl"

// The draw's material offset is its emitter's index: the material's own is the emitter's.
#define HITS_ALONE
#include "material.glsl"
#include "particle_heat.glsl"

layout(std430, set = 0, binding = 14) readonly buffer EmitterList
{
	Emitter emitters[];
};

// The opaque surfaces' depth, as the opaque pass left it.
layout(set = 0, binding = 22) uniform sampler2D sceneDepth;

layout(location = 0) in vec3 fragWay;
layout(location = 1) in vec3 fragRay;
layout(location = 2) flat in vec3 fragFrom;
layout(location = 3) flat in vec4 fragColor;
layout(location = 4) flat in float fragWidth;
layout(location = 5) flat in uvec2 fragFrames;
layout(location = 6) flat in float fragShare;
// The veil before it (hazed.glsl), taken once for the whole of it: the light it adds, and what it lets through.
layout(location = 7) flat in vec3 fragVeilLight;
layout(location = 8) flat in vec3 fragVeilThrough;

#ifdef LENS_LAYER
#include "lens_layer.glsl"
#else
layout(location = 0, index = 0) out vec4 outColor;
layout(location = 0, index = 1) out vec4 outThrough;
#endif

// How far apart a pixel's samples are along its ray, in texels of the volume. The four pixels of a quad take theirs at
// a quarter of that from one another and share what they find. As far on every ray, so that no line shows where one has a
// sample more than the next.
#ifdef LENS_LAYER
// What it counts as is smooth, and wants no more.
const float kSampleTexels = 40.0;
#else
const float kSampleTexels = 10.0;
#endif
const float kQuad = 4.0;
// How much the surfaces of a quad's pixels differ in depth, as a share of it, for each to take all four's samples itself,
// so that a flame behind an edge is not laid over what is before it.
const float kApart = 0.05;
// How many pixels a texel is at the most, in the volume's middle, where each pixel takes all its samples itself at the best.
const float kMostFinePixels = 16.0;
// The least a flame lets through, for one of an opacity of 1 to be none it cannot take a power of.
const float kLeastClear = 0.01;
// What a surface shows of itself, at the most, for the flame before it to be what is seen there.
const float kMostlyHidden = 0.8;
// The least a step is taken to hide, to be divided by.
const float kLeastHidden = 1.0e-4;
// A sample is of one of the two frames it is between, by how near each is and a chance so far on from the last sample's:
// the golden ratio's share, which spreads any few evenly. Every quad has the same, so that they do not show as grain.
const float kNextChance = 0.61803399;

// The sheet as it is read: its tiles across and down, a tile's texels, and the level.
struct VolumeSheet
{
	uint image;
	vec4 tiles;
	vec4 frames;
	vec4 volume;
	vec2 texels;
	float level;
};

vec4 TileTexel(VolumeSheet sheet, uint cell, uint tile, vec2 within)
{
	uvec2 frames = uvec2(cell % uint(sheet.frames.x), cell / uint(sheet.frames.x));
	uvec2 at = frames * uvec2(sheet.volume.xy) +
	           uvec2(tile % uint(sheet.volume.x), tile / uint(sheet.volume.x));
	return textureLod(
	    sampler2D(materialTextures[sheet.image], edgeSampler),
	    SheetCoordinate(sheet.tiles, at.y * uint(sheet.tiles.x) + at.x, within, sheet.texels, sheet.level),
	    sheet.level);
}

float HeatAt(VolumeSheet sheet, uint cell, uint tiles, vec3 within)
{
	VolumeLevels levels = VolumeLevelsAt(within.y, tiles);
	vec4 texel = TileTexel(sheet, cell, levels.tile, within.xz);
	float above = levels.channel + 1u < kVolumeLevelsATile
	                  ? texel[levels.channel + 1u]
	                  : TileTexel(sheet, cell, levels.tile + 1u, within.xz).x;
	return mix(texel[levels.channel], above, levels.share);
}

// The mean of what a quad's four pixels have.
vec4 QuadMean(vec4 value, vec2 quarter)
{
	value += dFdxFine(value) * (0.5 - quarter.x);
	return value + dFdyFine(value) * (0.5 - quarter.y);
}

void main()
{
	Emitter emitter = emitters[draw.materialOffset];
	uint material = emitter.picture.y;
	float nearPlane = frame.clusterDepth.x;
	float surface = ViewDepthOfReversed(texelFetch(sceneDepth, ivec2(gl_FragCoord.xy), 0).r, nearPlane);
	vec2 span = VolumeSpan(fragFrom, fragWay);
	span = vec2(max(span.x, nearPlane), min(span.y, surface));

	VolumeSheet sheet;
	uint word = MaterialTextureWordOf(material, kParticleMaskTexture);
	sheet.image = word & kMaterialIndexMask;
	sheet.frames = MaterialParameterOf(material, kParticleSheet);
	sheet.volume = MaterialParameterOf(material, kParticleVolume);
	sheet.tiles = vec4(sheet.frames.xy * sheet.volume.xy, 0.0, 0.0);
	sheet.texels = vec2(textureSize(sampler2D(materialTextures[sheet.image], edgeSampler), 0)) / sheet.tiles.xy;
	sheet.level = SheetLevel(
	    min(sheet.texels.x, sheet.texels.y), span.x * frame.environment.y / fragWidth,
	    MaterialWordMinLod(word));
	uint tiles = uint(sheet.volume.x * sheet.volume.y);

	float metres = length(fragRay);
	vec2 quarter = vec2(ivec2(gl_FragCoord.xy) & 1);
	float turn = (quarter.x + 2.0 * quarter.y) / kQuad;
	float away = min(surface, span.y);
	float uneven = max(abs(dFdxFine(away)), abs(dFdyFine(away))) > kApart * away ? 1.0 : 0.0;
	// Or where the light of smoke is worked out at each pixel, the best there is (Render::IRenderer::SetFineSmoke).
	// But not so near that a texel is many pixels, where four together miss nothing and it would take the whole frame.
	vec3 fromMiddle = (fragFrom - 0.5) * vec3(1.0, sheet.volume.z, 1.0);
	bool fine = emitter.picture.w != 0u &&
	            length(fromMiddle) * frame.environment.y * sheet.texels.x * kMostFinePixels > 1.0;
	bool alone = fine || QuadMean(vec4(uneven), quarter).x > 0.0;
	float stride = fragWidth * kSampleTexels / (sheet.texels.x * metres * (alone ? kQuad : 1.0));
	// Of the depth of flame that gives the whole of its light, how much each sample stands for.
	float deep = stride * metres / (sheet.volume.w * fragWidth);
	// Every other quad's, as a board is chequered, are half as far again between, or a thin flame shows as a ladder of them.
	// The board changes over each frame, as the jitter does its side, for temporal anti-aliasing to even out by two.
	ivec2 quad = ivec2(gl_FragCoord.xy) >> 1;
	int side = jitter.x < 0.0 ? 1 : 0;
	float between = float((quad.x ^ quad.y ^ side) & 1) * 0.5;
	float start = turn + between / kQuad;
	// A pixel that takes them all has them of both frames, and its neighbours the same ones, not to show as grain.
	float chance = alone ? 0.0 : turn;

	vec3 light = vec3(0.0);
	float through = 1.0;
	// The depths its light is from, each times its share.
	float depths = 0.0;
	// How thick to light the hottest flame is over that depth.
	float thick = -log(clamp(1.0 - fragColor.a, kLeastClear, 1.0));
	float at = span.x + stride * start;
	for (uint index = 0u; at < span.y; ++index, at += stride)
	{
		uint cell = fract(chance + float(index) * kNextChance) < fragShare ? fragFrames.y : fragFrames.x;
		float heat = HeatAt(sheet, cell, tiles, fragFrom + fragWay * at);
		if (heat <= 0.0)
			continue;
		float shown = deep * ParticleSoftFade((surface - at) * metres, emitter.layering.y);
		// The flame hides some of its own light within a step, so a long one gives no more than short ones do.
		float hides = max(shown * heat * thick, kLeastHidden);
		float passes = exp(-hides);
		vec3 step = HeatLight(material, kParticleHeats, heat) * (through * shown * (1.0 - passes) / hides);
		light += step;
		depths += LaidOver(step) * at;
		through *= passes;
	}
	vec4 mean = alone ? vec4(light, through) : QuadMean(vec4(light, through), quarter);
#ifdef LENS_LAYER
	float given = LaidOver(light);
	LayLens(given > 0.0 ? nearPlane * given / depths : 0.0, Exposed(mean.rgb * fragColor.rgb), 1.0 - mean.a);
#else
	light = Exposed(mean.rgb * fragColor.rgb);
	if (kHazed)
		light = Hazed(Veil(fragVeilLight, fragVeilThrough), light, vec3(mean.a));
	// Over what it mostly hides its mark stands alone: a polished surface's own is below 0, and would drown it, and temporal
	// anti-aliasing would hold that surface's thin lines before the flame.
	float kept = mean.a < kMostlyHidden ? 0.0 : 1.0;
	outColor = vec4(light, (emitter.layering.z != 0.0 ? PassingLight(light) : LaidOver(light)) + 1.0 - kept);
	outThrough = vec4(vec3(mean.a), kept);
#endif
}
