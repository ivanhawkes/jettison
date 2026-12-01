// The material's block (material_block.glsl) and the texture table its slots index. A program that
// includes this enables GL_EXT_nonuniform_qualifier, which the table's unsized array needs.
//
// Every draw has one material, its offset a push constant, so a slot's index is the same across the
// draw and needs no nonuniformEXT.

#include "material_block.glsl"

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
// mask (wrinkles.glsl).
const uint kBlackTexture = 1u;

vec4 MaterialTexture(uint slot, vec2 uv)
{
	return texture(sampler2D(materialTextures[MaterialTextureIndex(slot)], materialSampler), uv);
}

vec4 MaterialTextureGrad(uint slot, vec2 uv, vec2 uvDx, vec2 uvDy)
{
	return textureGrad(
	    sampler2D(materialTextures[MaterialTextureIndex(slot)], materialSampler), uv, uvDx, uvDy);
}
