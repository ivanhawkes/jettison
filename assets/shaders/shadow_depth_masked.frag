#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

#include "alpha_test.glsl"
#include "draw.glsl"
#include "material.glsl"
#include "mesh_tex_coords.glsl"

// An alpha-tested material's shadow (docs/rendering.md, "Alpha-tested materials"): the cascade's
// depth, with shadow_depth_masked.vert (mesh.vert with SHADOW_DEPTH and ALPHA_TEST), where its alpha
// passes, by the rule for one sample (CoversOneSample), which a ray that meets it takes too (rays.glsl).
layout(location = 0) in vec4 fragColor;

void main()
{
	float coverage = MaterialMaskedCoverage(
	    MaterialTexture(kAlphaTestBaseColorTexture, MaterialTexCoord(kAlphaTestBaseColorTexture)),
	    fragColor);
	if (!CoversOneSample(coverage, MaterialParameter(kAlphaTestCutoff).xy))
		discard;
}
