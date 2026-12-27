// The material's block (material_block.glsl) and the texture table its slots index. A program that
// includes this enables GL_EXT_nonuniform_qualifier, which the table's unsized array needs.
//
// Every draw has one material, its offset a push constant, so a slot's index is the same across the
// draw and needs no nonuniformEXT.

// A program that reads hits' materials alone (HITS_ALONE, material_block.glsl) has the table and no draw's
// lookups, and names the set the table is in (MATERIAL_TEXTURE_SET) where its own second is another's.

#ifndef JETTISON_MATERIAL_GLSL
#define JETTISON_MATERIAL_GLSL

#extension GL_ARB_sparse_texture_clamp : require

#include "material_block.glsl"

// The texture table: every material texture, at the index its resource took when it finished, and
// the one sampler they are read with. Elements no texture holds are unbound.
#ifndef MATERIAL_TEXTURE_SET
#define MATERIAL_TEXTURE_SET 1
#endif
layout(set = MATERIAL_TEXTURE_SET, binding = 0) uniform texture2D materialTextures[];
layout(set = MATERIAL_TEXTURE_SET, binding = 1) uniform sampler materialSampler;

// The same but for its edges, which it holds a coordinate past them to and does not go round.
layout(set = MATERIAL_TEXTURE_SET, binding = 2) uniform sampler edgeSampler;

// The texture table's element of the flat normal an empty normal-map slot holds (Geometry::TextureFallback::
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

#ifndef HITS_ALONE
// A texture whose finer levels are fading in is sampled no finer than its slot's level
// (MaterialTextureMinLod), the sampler's own level clamped to it (the MinLod operand, the device's
// shaderResourceMinLod), so the filtering is the device's own, anisotropy and all. Every other draws
// as it always has. The clamp is the draw's, from its material's block, so the branch on it is the
// whole quad's.
vec4 MaterialTexture(uint slot, vec2 uv)
{
	uint index = MaterialTextureIndex(slot);
	float minLod = MaterialTextureMinLod(slot);
	if (minLod <= 0.0)
		return texture(sampler2D(materialTextures[index], materialSampler), uv);
	return textureClampARB(sampler2D(materialTextures[index], materialSampler), uv, minLod);
}

// As MaterialTexture, the derivatives given.
vec4 MaterialTextureGrad(uint slot, vec2 uv, vec2 uvDx, vec2 uvDy)
{
	uint index = MaterialTextureIndex(slot);
	float minLod = MaterialTextureMinLod(slot);
	if (minLod <= 0.0)
		return textureGrad(sampler2D(materialTextures[index], materialSampler), uv, uvDx, uvDy);
	return textureGradClampARB(
	    sampler2D(materialTextures[index], materialSampler), uv, uvDx, uvDy, minLod);
}

#ifdef JETTISON_ALPHA_TEST_GLSL
// A masked material's coverage of a texel of its base colour, by its base colour and alphaTest
// (alpha_test.glsl), which the opaque pass and the masked depth programs read alike.
float MaterialMaskedCoverage(vec4 texel, vec4 vertexColor)
{
	return MaskedCoverage(
	    texel, MaterialParameter(kAlphaTestBaseColor), vertexColor,
	    MaterialParameter(kAlphaTestCutoff).xy);
}
#endif
#endif

#endif
