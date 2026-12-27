// The texture coordinate sets mesh.vert hands a fragment stage: all eight, two to a vec4, each the
// set the material's slots read or zeros (material_block.glsl). Every program drawn over mesh.vert but
// planet's and the depth passes' declares them, since the validation layer reports an output no stage
// reads.

#include "vertex_reads.glsl"

layout(location = 10) in vec4 fragTexCoordSets[4];

// The texture coordinates a slot reads through: its set's, or zeros for none.
vec2 MaterialTexCoord(uint slot)
{
	uint set = MaterialSlotSet(slot);
	if (set == kMaterialNoSet)
		return vec2(0.0);
	if ((kVertexReads & kReadsSets) == 0u)
		return fragTexCoordSets[0].xy;
	vec4 pair = fragTexCoordSets[set / 2u];
	return set % 2u == 0u ? pair.xy : pair.zw;
}
