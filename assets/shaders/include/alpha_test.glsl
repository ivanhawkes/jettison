// An alpha-tested material's coverage (docs/rendering.md, "Alpha-tested materials"): glTF's MASK, its
// base colour's alpha against its cutoff, as a share of the pixel's samples that alpha to coverage
// covers. The alpha is sharpened to the cutoff over the width of a pixel, so the edge is as wide as a
// pixel and no wider, rather than the alpha's own blur across the texture: a cut-out under MSAA
// rather than a smear. An alpha flat across the pixel has no edge to sharpen, and is covered whole
// where it reaches the cutoff, as glTF's test has it, or not at all. The opaque pass (mesh.frag) and
// the depth prepass (depth_prepass.frag) cover the same samples only if they compute the same number,
// so it is `precise`: no stage may contract or reorder it differently. A cascade, which has one
// sample, draws where it is at least a half, or a fifth with soft coverage. MaskedCoverageOf is in the subset of GLSL that GLM also
// accepts, so the render suite runs it.

#ifndef JETTISON_ALPHA_TEST_GLSL
#define JETTISON_ALPHA_TEST_GLSL

// mesh.program.yaml's: the base colour's slot and parameter, and alphaTest, whose x is the cutoff.
// The masked depth programs read them as mesh.frag does, so a masked program lays them out as mesh
// does, or it is refused (Geometry::ReadProgram).
const uint kAlphaTestBaseColorTexture = 0u;
const uint kAlphaTestBaseColor = 0u;
const uint kAlphaTestCutoff = 18u;

// The C++ that holds a masked program to the layout above (Geometry::ReadProgram) reads it alone.
#ifndef JETTISON_ALPHA_TEST_LAYOUT
// The least the alpha is taken to change across a pixel for an edge: less is a texture flat across
// the pixel, or a surface seen square on with no map, which glTF's test covers whole or not at all.
const float kMinAlphaWidth = 1.0e-4f;

// The most an alpha is: a cutoff past it covers nothing, however the alpha changes across a pixel,
// rather than the sharpened edge's share of a pixel whose alpha spans the cutoff's distance.
const float kMostAlpha = 1.0f;

// The sharpened edge's share at the cutoff: the middle of the pixel's width.
const float kEdgeMiddle = 0.5f;

// The coverage of an alpha that changes by alphaWidth across the pixel (fwidth).
float MaskedCoverageOf(float alpha, float alphaWidth, float cutoff)
{
	precise float edge = (alpha - cutoff) / max(alphaWidth, kMinAlphaWidth) + kEdgeMiddle;
	if (cutoff > kMostAlpha)
		return 0.0f;
	if (alphaWidth < kMinAlphaWidth)
		return alpha >= cutoff ? 1.0f : 0.0f;
	return clamp(edge, 0.0f, 1.0f);
}

// Soft coverage: the alpha times a gain. Where it reaches kWholeCovered the surface is there, with depth;
// the fringe, where there is less of it, is blended over what is behind, so a strand thinner than a pixel is
// a faint line and not a pattern of dots.
const float kWholeCovered = 0.95f;

// The least coverage that counts where there is no share of it to take.
const float kHalfCovered = 0.5f;

float SoftCoverageOf(float alpha, float gain)
{
	precise float coverage = alpha * gain;
	return clamp(coverage, 0.0f, 1.0f);
}

// How broad a pixel is on a surface, in metres, where the fringe starts to give way to a harder edge,
// and where there is none left of it, so none is drawn: a strand is then a fiftieth of its breadth.
const float kFringeFades = 0.0035f;
const float kFringeEnds = 0.005f;

// The least soft coverage that is laid with depth at a pixel that broad: with no fringe, half of it.
float LeastLaid(float pixelMetres)
{
	float gone = clamp((pixelMetres - kFringeFades) / (kFringeEnds - kFringeFades), 0.0f, 1.0f);
	return kWholeCovered + (kHalfCovered - kWholeCovered) * gone;
}

// The share of a pixel's samples the depth prepass covers.
float LaidCoverage(float coverage, vec2 test, float pixelMetres)
{
	if (test.y <= 0.0f)
		return coverage;
	return coverage >= LeastLaid(pixelMetres) ? 1.0f : 0.0f;
}

// The share of its pixel the fringe covers, from the least of it given that shows: none where it is
// laid.
float FringeCoverage(float coverage, float least, float pixelMetres)
{
	float laid = LeastLaid(pixelMetres);
	if (coverage >= laid)
		return 0.0f;
	float left = (laid - kHalfCovered) / (kWholeCovered - kHalfCovered);
	return max(coverage - least, 0.0f) / (1.0f - least) * left;
}

// The least coverage that counts where there is one sample, a cascade's texel or a ray: half of it, or, with
// soft coverage, a fifth, since a card's strands thinner than a texel still stop their share of the light
// and cards lie several deep (by Betty's ear and hair beside Unreal's strands, docs/metahuman-shading.md).
const float kSoftCovered = 0.2f;

bool CoversOneSample(float coverage, vec2 test)
{
	return coverage >= (test.y > 0.0f ? kSoftCovered : kHalfCovered);
}

// Soft coverage everyday hair's fringe and any ray take for none, and a ray for the whole of it.
// Between them it is a share of the ray, and what a micromap answers for lies beyond them
// (Geometry::BakeOpacity).
const float kFaintCovered = 0.05f;
const float kWholeToRay = 0.9f;

// The share of a ray's light a surface stops that it meets at an alpha: all or none by a cutoff, and with soft
// coverage as much as is there, since a strand thinner than the ray darkens by its share.
float StoppedShare(float alpha, vec2 test)
{
	if (test.y <= 0.0f)
		return CoversOneSample(MaskedCoverageOf(alpha, 0.0f, test.x), test) ? 1.0f : 0.0f;
	return clamp((alpha * test.y - kFaintCovered) / (kWholeToRay - kFaintCovered), 0.0f, 1.0f);
}

// fwidth is GLSL's alone. test is the alphaTest parameter: x the cutoff, y soft coverage's gain, or 0.
// Nor has a program with no draw of its own a pixel to take them over (HITS_ALONE, rays.glsl).
#if !defined(__cplusplus) && !defined(HITS_ALONE)
float MaskedCoverage(vec4 texel, vec4 baseColor, vec4 vertexColor, vec2 test)
{
	precise float alpha = texel.a * baseColor.a * vertexColor.a;
	if (test.y > 0.0f)
		return SoftCoverageOf(alpha, test.y);
	precise float alphaWidth = fwidth(alpha);
	return MaskedCoverageOf(alpha, alphaWidth, test.x);
}
#endif
#endif

#endif
