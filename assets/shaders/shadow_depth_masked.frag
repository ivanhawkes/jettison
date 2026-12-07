#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

#include "alpha_test.glsl"
#include "draw.glsl"
#include "material.glsl"
#include "mesh_tex_coords.glsl"

// An alpha-tested material's shadow (docs/rendering.md, "Alpha-tested materials"): the cascade's
// depth, with shadow_depth_masked.vert (mesh.vert with SHADOW_DEPTH and ALPHA_TEST), where its alpha
// passes. A cascade has one sample, so a fragment is drawn where it would cover at least half of them, or,
// with soft coverage, a fifth.
layout(location = 0) in vec4 fragColor;

const float kHalfCovered = 0.5;

// Soft coverage's: a card's strands thinner than a texel still stop their share of the light, and cards
// lie several deep. By Betty's ear and hair beside Unreal's strands (docs/metahuman-shading.md).
const float kSoftCovered = 0.2;

void main()
{
	vec2 test = MaterialParameter(kAlphaTestCutoff).xy;
	float coverage = MaskedCoverage(
	    MaterialTexture(kAlphaTestBaseColorTexture, MaterialTexCoord(kAlphaTestBaseColorTexture)),
	    MaterialParameter(kAlphaTestBaseColor), fragColor, test);
	if (coverage < (test.y > 0.0 ? kSoftCovered : kHalfCovered))
		discard;
}
