// The texture table: every material texture, at the index its resource took when it finished, and
// the samplers they are read with. Elements no texture holds are unbound. For any stage that is lit
// (light_list.glsl) or draws a material (material.glsl).
//
// A program names the set the table is in (MATERIAL_TEXTURE_SET) where its own second is another's.

#ifndef JETTISON_TEXTURE_TABLE_GLSL
#define JETTISON_TEXTURE_TABLE_GLSL

#extension GL_EXT_nonuniform_qualifier : require

#ifndef MATERIAL_TEXTURE_SET
#define MATERIAL_TEXTURE_SET 1
#endif
layout(set = MATERIAL_TEXTURE_SET, binding = 0) uniform texture2D materialTextures[];
layout(set = MATERIAL_TEXTURE_SET, binding = 1) uniform sampler materialSampler;

// The same but for its edges, which it holds a coordinate past them to and does not go round.
layout(set = MATERIAL_TEXTURE_SET, binding = 2) uniform sampler edgeSampler;

#endif
