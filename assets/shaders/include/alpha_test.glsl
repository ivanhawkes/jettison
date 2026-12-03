// An alpha-tested material's coverage (docs/rendering.md, "Alpha-tested materials"): glTF's MASK, its
// base colour's alpha against its cutoff, as a share of the pixel's samples that alpha to coverage
// covers. The alpha is sharpened to the cutoff over the width of a pixel, so the edge is as wide as a
// pixel and no wider, rather than the alpha's own blur across the texture: a cut-out under MSAA
// rather than a smear. The opaque pass (mesh.frag) and the depth prepass (depth_prepass.frag) cover
// the same samples only if they compute the same number, so it is `precise`: no stage may contract or
// reorder it differently. A cascade, which has one sample, draws where it is at least a half.

#ifndef JETTISON_ALPHA_TEST_GLSL
#define JETTISON_ALPHA_TEST_GLSL

// mesh.program.yaml's: the base colour's slot and parameter, and alphaTest, whose x is the cutoff.
// The masked depth programs read them as mesh.frag does, so a masked program lays them out as mesh
// does, or it is refused (Render::ReadProgram).
const uint kAlphaTestBaseColorTexture = 0u;
const uint kAlphaTestBaseColor = 0u;
const uint kAlphaTestCutoff = 19u;

// The C++ that holds a masked program to the layout above (Render::ReadProgram) reads it alone.
#ifndef JETTISON_ALPHA_TEST_LAYOUT
// The least the alpha is taken to change across a pixel: a texture flat across one, or a surface
// seen square on with no map, would divide by none.
const float kMinAlphaWidth = 1.0e-4;

// The most an alpha is: a cutoff past it covers nothing, however the alpha changes across a pixel,
// rather than the sharpened edge's share of a pixel whose alpha spans the cutoff's distance.
const float kMostAlpha = 1.0;

float MaskedCoverage(vec4 texel, vec4 baseColor, vec4 vertexColor, float cutoff)
{
	if (cutoff > kMostAlpha)
		return 0.0;
	precise float alpha = texel.a * baseColor.a * vertexColor.a;
	precise float coverage = (alpha - cutoff) / max(fwidth(alpha), kMinAlphaWidth) + 0.5;
	return clamp(coverage, 0.0, 1.0);
}
#endif

#endif
