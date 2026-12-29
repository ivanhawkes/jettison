// What a transparent draw leaves depth of field (docs/rendering-effects.md, "Depth of field"): its own depth, by how
// much of the pixel is its own, over what the draws behind it left. Each such program is built again with LENS_LAYER,
// under its name with _lens (Render::kLensVariantSuffix), and drawn again with it in a frame with a lens
// (Renderer::RecordLensLayers): what it adds and what it lets through take both of the outputs a blend may have.

#ifndef JETTISON_LENS_LAYER_GLSL
#define JETTISON_LENS_LAYER_GLSL

#include "post.glsl"

// x: the depth times y, how much it counts; w: the same, which the blend takes from what is behind.
layout(location = 0) out vec4 outLayer;

// A draw at a reversed depth that adds this light, in the display's whites, and covers this much.
void LayLens(float depth, vec3 light, float cover)
{
	float counts = DofLayerCounts(LaidOver(light), cover);
	outLayer = vec4(depth * counts, counts, 0.0, counts);
}

#endif
