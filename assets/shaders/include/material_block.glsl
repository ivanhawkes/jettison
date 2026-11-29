// The material: a block in the frame's material buffer from the draw's materialOffset, its texture
// slots first, one index into the texture table each, packed four to a uvec4, then the mesh's sets it
// reads, one uvec4, then its parameters, one vec4 each in the program's descriptor's order
// (shaders/<program>.program.yaml). Render's MaterialCache writes it. The vertex stage reads the sets
// it fetches from here; material.glsl adds the texture table, for the fragment stage.
//
// Every draw has one material, its offset a push constant, so what the block holds is the same
// across the draw.

layout(std430, set = 0, binding = 3) readonly buffer MaterialBlocks
{
	uvec4 materialWords[];
};

// Render::kMaterialTextureSlots (render/Material.h), and the uvec4s its indices take.
const uint kMaterialTextureSlots = 16u;
const uint kMaterialSlotVectors = kMaterialTextureSlots / 4u;

// Render::MaterialSets::kNoSet: a slot that reads no texture coordinate set. A slot's set takes
// kMaterialSetBits of a word, kMaterialSetsPerWord slots to one (MaterialCache::AppendBlock).
const uint kMaterialNoSet = 15u;
const uint kMaterialSetBits = 4u;
const uint kMaterialSetsPerWord = 8u;

vec4 MaterialParameter(uint index)
{
	return uintBitsToFloat(materialWords[draw.materialOffset + kMaterialSlotVectors + 1u + index]);
}

uint MaterialTextureIndex(uint slot)
{
	return materialWords[draw.materialOffset + slot / 4u][slot % 4u];
}

// Render::MaterialSets: x and y, each slot's texture coordinate set, a nibble a slot, slot 0 lowest;
// z, the sets the vertex stage fetches, a bit a set; w, one more than the colour set the program
// multiplies by, 0 for white.
uvec4 MaterialSets()
{
	return materialWords[draw.materialOffset + kMaterialSlotVectors];
}

uint MaterialSlotSet(uint slot)
{
	uvec4 sets = MaterialSets();
	uint word = slot < kMaterialSetsPerWord ? sets.x : sets.y;
	return (word >> ((slot % kMaterialSetsPerWord) * kMaterialSetBits)) & kMaterialNoSet;
}
