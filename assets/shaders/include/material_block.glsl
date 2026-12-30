// The material: a block in the frame's material buffer from the draw's materialOffset, its texture
// slots first, one index into the texture table each, packed four to a uvec4, then the mesh's sets it
// reads, two uvec4s, then its parameters, one vec4 each in the program's descriptor's order
// (shaders/<program>.program.yaml). Render's MaterialCache writes it. The vertex stage reads the sets
// it fetches from here; material.glsl adds the texture table, for the fragment stage.
//
// Every draw has one material, its offset a push constant, so what the block holds is the same
// across the draw. What a ray hits has another's, by its own offset (rays.glsl's RayGeometry), so each
// read comes twice, the one named Of taking the offset. A program that reads hits' alone, with no draw of its
// own, defines HITS_ALONE and has only those.

#ifndef JETTISON_MATERIAL_BLOCK_GLSL
#define JETTISON_MATERIAL_BLOCK_GLSL

layout(std430, set = 0, binding = 3) readonly buffer MaterialBlocks
{
	uvec4 materialWords[];
};

// Geometry::kMaterialTextureSlots (geometry/Material.h), and the uvec4s its indices take.
const uint kMaterialTextureSlots = 48u;
const uint kMaterialSlotVectors = kMaterialTextureSlots / 4u;

// Geometry::MaterialSets::kNoSet: a slot that reads no texture coordinate set. A slot's set takes
// kMaterialSetBits of a word, kMaterialSetsPerWord slots to one (MaterialCache::AppendBlock).
const uint kMaterialNoSet = 15u;
const uint kMaterialSetBits = 4u;
const uint kMaterialSetsPerWord = 8u;

// The uvec4s the sets take: the slots', kMaterialSetsPerWord to a word and four words to a uvec4, then
// one with the sets the vertex stage fetches and the colour set.
const uint kMaterialSlotSetVectors = (kMaterialTextureSlots / kMaterialSetsPerWord + 3u) / 4u;
const uint kMaterialSetVectors = kMaterialSlotSetVectors + 1u;

vec4 MaterialParameterOf(uint material, uint index)
{
	return uintBitsToFloat(
	    materialWords[material + kMaterialSlotVectors + kMaterialSetVectors + index]);
}

#ifndef HITS_ALONE
vec4 MaterialParameter(uint index)
{
	return MaterialParameterOf(draw.materialOffset, index);
}
#endif

// A slot's word: its texture's index into the table in the low kMaterialLodShift bits, and above
// them the level the texture is sampled no finer than, in kMaterialLodStep steps, while its finer
// levels fade in as they stream (docs/rendering.md, "The texture fade"); 0 for none, nearly always.
// MaterialCache::SlotWord writes it.
const uint kMaterialLodShift = 16u;
const uint kMaterialIndexMask = (1u << kMaterialLodShift) - 1u;
const float kMaterialLodStep = 1.0 / 256.0;

uint MaterialTextureWordOf(uint material, uint slot)
{
	return materialWords[material + slot / 4u][slot % 4u];
}

#ifndef HITS_ALONE
uint MaterialTextureWord(uint slot)
{
	return MaterialTextureWordOf(draw.materialOffset, slot);
}
#endif

float MaterialWordMinLod(uint word)
{
	return float(word >> kMaterialLodShift) * kMaterialLodStep;
}

#ifndef HITS_ALONE
uint MaterialTextureIndex(uint slot)
{
	return MaterialTextureWord(slot) & kMaterialIndexMask;
}

float MaterialTextureMinLod(uint slot)
{
	return MaterialWordMinLod(MaterialTextureWord(slot));
}
#endif

// Geometry::MaterialSets: x, the sets the vertex stage fetches, a bit a set; y, one more than the colour
// set the program multiplies by, 0 for white; z, one more than the colour set that holds the skin's
// thickness, 0 for none (J105). w is how a ray that hits the material reads it, one of the kHit below.
uvec4 MaterialSetsOf(uint material)
{
	return materialWords[material + kMaterialSlotVectors + kMaterialSlotSetVectors];
}

#ifndef HITS_ALONE
uvec4 MaterialSets()
{
	return MaterialSetsOf(draw.materialOffset);
}
#endif

// Geometry::ProgramHit (geometry/Material.h).
const uint kHitPlain = 0u;
const uint kHitSurface = 1u;
const uint kHitTriplanar = 2u;
const uint kHitGlow = 3u;
const uint kHitGround = 4u;
const uint kHitLeaf = 5u;
const uint kHitPane = 6u;

// Each slot's texture coordinate set, a nibble a slot, slot 0 lowest, the slot sets' vectors after the
// slots.
uint MaterialSlotSetOf(uint material, uint slot)
{
	uint index = slot / kMaterialSetsPerWord;
	uint word = materialWords[material + kMaterialSlotVectors + index / 4u][index % 4u];
	return (word >> ((slot % kMaterialSetsPerWord) * kMaterialSetBits)) & kMaterialNoSet;
}

#ifndef HITS_ALONE
uint MaterialSlotSet(uint slot)
{
	return MaterialSlotSetOf(draw.materialOffset, slot);
}
#endif

#endif
