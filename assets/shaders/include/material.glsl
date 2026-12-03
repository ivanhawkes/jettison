// The material's block (material_block.glsl) and the texture table its slots index. A program that
// includes this enables GL_EXT_nonuniform_qualifier, which the table's unsized array needs.
//
// Every draw has one material, its offset a push constant, so a slot's index is the same across the
// draw and needs no nonuniformEXT.

#include "material_block.glsl"
#include "texture_lod.glsl"

// The texture table: every material texture, at the index its resource took when it finished, and
// the one sampler they are read with. Elements no texture holds are unbound.
layout(set = 1, binding = 0) uniform texture2D materialTextures[];
layout(set = 1, binding = 1) uniform sampler materialSampler;

// The texture table's element of the flat normal an empty normal-map slot holds (Render::TextureFallback::
// FlatNormal, the third of the fallbacks that fill the table's first elements): a program skips a
// normal map whose slot holds it, exactly as a surface with none.
const uint kFlatNormalTexture = 2u;

// The texture table's element of the white an empty slot whose fallback is White holds (the first
// of the fallbacks): a program that must tell a map from none, as the anisotropy's direction does,
// compares with it.
const uint kWhiteTexture = 0u;

// The element of the black an empty slot whose fallback is Black holds, the second: an empty wrinkle
// mask or colour map (wrinkles.glsl).
const uint kBlackTexture = 1u;

// The most anisotropy the material sampler filters with: Render::kMaterialAnisotropy, or none on a CPU
// (DeviceContext::MaterialAnisotropy), which the pipeline sets (PipelineCache's kAnisotropyConstant).
layout(constant_id = 1) const float kMaterialAnisotropy = 16.0;

// A texture's element sampled no finer than minLod, at derivatives the device takes the level lod
// for: the derivatives stretched by the levels between, which raises the device's level by as many,
// anisotropy and all. A bias would be held to the device's maxSamplerLodBias (15 on the RTX 5060 Ti and
// 5070 Ti, 16 on lavapipe, vulkaninfo 2026-12-03), short of the levels a strong magnification or a
// footprint of none needs. A footprint of none, whose stretch is no number, is sampled at minLod
// itself.
vec4 SampleNoFinerThan(uint index, vec2 uv, vec2 uvDx, vec2 uvDy, float lod, float minLod)
{
	float stretch = exp2(max(minLod - lod, 0.0));
	if (isinf(stretch) || isnan(stretch) || (uvDx == vec2(0.0) && uvDy == vec2(0.0)))
		return textureLod(sampler2D(materialTextures[index], materialSampler), uv, minLod);
	return textureGrad(
	    sampler2D(materialTextures[index], materialSampler), uv, uvDx * stretch, uvDy * stretch);
}

// A texture whose finer levels are fading in is sampled no finer than its slot's level
// (MaterialTextureMinLod), from the level the device would take (textureQueryLod), so the filtering
// is the device's own. Every other draws as it always has. The clamp is the draw's, from its material's
// block, so the branch on it is the whole quad's; the derivatives and the device's level are taken
// before any pixel's own level decides anything, and the sample after them is explicit, so a quad whose
// pixels lie either side of the clamp samples as one, and one whose level passes the clamp samples at
// the derivatives the device would have taken.
vec4 MaterialTexture(uint slot, vec2 uv)
{
	uint index = MaterialTextureIndex(slot);
	float minLod = MaterialTextureMinLod(slot);
	if (minLod <= 0.0)
		return texture(sampler2D(materialTextures[index], materialSampler), uv);
	vec2 uvDx = dFdx(uv);
	vec2 uvDy = dFdy(uv);
	float lod = textureQueryLod(sampler2D(materialTextures[index], materialSampler), uv).y;
	return SampleNoFinerThan(index, uv, uvDx, uvDy, lod, minLod);
}

// As MaterialTexture, the derivatives given: the level the material sampler takes for them, at its
// anisotropy.
vec4 MaterialTextureGrad(uint slot, vec2 uv, vec2 uvDx, vec2 uvDy)
{
	uint index = MaterialTextureIndex(slot);
	float minLod = MaterialTextureMinLod(slot);
	if (minLod <= 0.0)
		return textureGrad(sampler2D(materialTextures[index], materialSampler), uv, uvDx, uvDy);
	vec2 size = vec2(textureSize(sampler2D(materialTextures[index], materialSampler), 0));
	float lod = FootprintLod(uvDx * size, uvDy * size, kMaterialAnisotropy);
	return SampleNoFinerThan(index, uv, uvDx, uvDy, lod, minLod);
}
