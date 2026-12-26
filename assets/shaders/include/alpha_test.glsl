// An alpha-tested material's coverage (docs/rendering.md, "Alpha-tested materials"): glTF's MASK, its
// base colour's alpha against its cutoff, all of its pixel or none; or with soft coverage, for strands
// thinner than a pixel, a share of it. The opaque pass (mesh.frag) draws where the depth prepass
// (depth_prepass.frag) laid the surface only if they compute the same number, so it is `precise`: no stage
// may contract or reorder it differently. A cascade, and a ray, draw where it is at least a half, or a fifth
// with soft coverage. What is not of a pixel is in the subset of GLSL that GLM also accepts, so the render
// suite runs it.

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
// The most an alpha is: a cutoff past it covers nothing.
const float kMostAlpha = 1.0f;

float MaskedCoverageOf(float alpha, float cutoff)
{
	return cutoff <= kMostAlpha && alpha >= cutoff ? 1.0f : 0.0f;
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

// How much of a surface's pixel the depth prepass lays: all or none.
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
		return CoversOneSample(MaskedCoverageOf(alpha, test.x), test) ? 1.0f : 0.0f;
	return clamp((alpha * test.y - kFaintCovered) / (kWholeToRay - kFaintCovered), 0.0f, 1.0f);
}

// test is the alphaTest parameter: x the cutoff, y soft coverage's gain, or 0. `precise` is GLSL's.
#ifndef __cplusplus
float MaskedCoverage(vec4 texel, vec4 baseColor, vec4 vertexColor, vec2 test)
{
	precise float alpha = texel.a * baseColor.a * vertexColor.a;
	if (test.y > 0.0f)
		return SoftCoverageOf(alpha, test.y);
	return MaskedCoverageOf(alpha, test.x);
}
#endif
#endif

#endif
