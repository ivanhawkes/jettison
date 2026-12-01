#version 450
#extension GL_GOOGLE_include_directive : require

#include "brdf.glsl"

// Pre-integrated skin's lookup table (docs/rendering.md, "Skin"): by n.l across, from -1 to 1, and down
// by the square root of the curvature over kSkinMaxCurvature, the diffusion IntegrateSkinDiffusion
// gives, by colour. The texel centres are the values integrated at, so lighting.glsl samples it at
// (n.l, curvature) directly, as it does the split sum's table.

layout(push_constant) uniform Lut
{
	uint sampleCount;
} lut;

layout(location = 0) in vec2 fragUv;
layout(location = 0) out vec4 outLut;

void main()
{
	float curvature = fragUv.y * fragUv.y * kSkinMaxCurvature;
	outLut = vec4(IntegrateSkinDiffusion(fragUv.x * 2.0 - 1.0, curvature, lut.sampleCount), 0.0);
}
