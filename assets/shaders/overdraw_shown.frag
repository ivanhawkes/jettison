#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
#define COSTS

// The view of overdraw, by what overdraw.frag counted: how many layers, as a colour, and which of them are the most, as a
// pattern.

#include "cost.glsl"
#include "frame.glsl"
#include "view.glsl"

layout(location = 0) in vec2 fragUv;
layout(location = 0) out vec4 outColor;

// The stripes and the dots, in pixels, and how bright they are of the rest.
const float kStripeEvery = 12.0;
const float kStripeWide = 4.0;
const float kDotEvery = 12.0;
const float kDotRadius = 3.0;
const float kPatternShade = 0.35;

void main()
{
	Costs costs = Costs(frame.costs);
	uvec2 here = uvec2(gl_FragCoord.xy);
	OverdrawPixel counted = OverdrawPixels(costs.more).at[here.y * uint(frame.clusterTile.z) + here.x];
	uint cutOut = counted.layers & ((1u << kOverdrawCutOutBits) - 1u);
	uint blended = (counted.layers >> kOverdrawCutOutBits) & ((1u << kOverdrawBlendedBits) - 1u);
	uint particles = counted.layers >> (kOverdrawCutOutBits + kOverdrawBlendedBits);

	// And what is seen there itself, a solid thing or the sky.
	float amount = float(1u + cutOut + blended + particles);

	// The solid things' shapes, by how squarely each faces the camera.
	vec3 at = ViewPointAtDepth(
	    gl_FragCoord.xy, frame.clusterTile.zw, vec2(frame.projection[0][0], frame.projection[1][1]),
	    ViewDepthOfReversed(uintBitsToFloat(counted.solid), frame.clusterDepth.x));
	vec3 face = cross(dFdx(at), dFdy(at));
	float facing = counted.solid == 0u ? 1.0 : abs(dot(face, at)) / max(length(face) * length(at), 1e-20);
	vec3 colour = CostColour(costs, CostShare(costs, amount)) * mix(kCostEdge, 1.0, facing);
	bool dark = false;
	if (particles > max(cutOut, blended))
		dark = length(mod(gl_FragCoord.xy, kDotEvery) - 0.5 * kDotEvery) < kDotRadius;
	else if (blended > cutOut)
		dark = mod(gl_FragCoord.x + gl_FragCoord.y, kStripeEvery) < kStripeWide;
	outColor = vec4(dark ? colour * kPatternShade : colour, 1.0);
	if (here == costs.pointer)
	{
		costs.under.element = counted.layers;
		costs.under.amount = amount;
	}
}
