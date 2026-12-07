#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

#include "alpha_test.glsl"
#include "draw.glsl"
#include "material.glsl"
#include "mesh_tex_coords.glsl"

// An alpha-tested material's shadow (docs/rendering.md, "Alpha-tested materials"): the cascade's
// depth, with shadow_depth_masked.vert (mesh.vert with SHADOW_DEPTH and ALPHA_TEST), where its alpha
// passes. A cascade has one sample, so a fragment is drawn where it would cover at least half of them.
layout(location = 0) in vec4 fragColor;

const float kHalfCovered = 0.5;

void main()
{
	float coverage = MaskedCoverage(
	    MaterialTexture(kAlphaTestBaseColorTexture, MaterialTexCoord(kAlphaTestBaseColorTexture)),
	    MaterialParameter(kAlphaTestBaseColor), fragColor, MaterialParameter(kAlphaTestCutoff).xy);
	if (coverage < kHalfCovered)
		discard;
}
