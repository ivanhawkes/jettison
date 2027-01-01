#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
#define COSTS

// The view of overdraw's count (docs/rendering.md, "The views of cost"): every layer of the scene once, into a word a
// pixel, and no picture. Built with the vertices of what it counts, under the name of each with _overdraw; NO_OBJECT is
// for those that hand on no object ID.

#include "cost.glsl"
#include "draw.glsl"
#include "frame.glsl"

// The depth test is the frame's own for what is laid over it.
layout(early_fragment_tests) in;

#ifndef NO_OBJECT
layout(location = 1) flat in uint fragObject;
#endif

// What is nearest at the pointer is found by the largest of a word, whose upper half is the depth's.
const uint kNearestMask = 0xffff0000u;

void main()
{
	Costs costs = Costs(frame.costs);
	OverdrawPixels pixels = OverdrawPixels(costs.more);
	uvec2 here = uvec2(gl_FragCoord.xy);
	uint pixel = here.y * uint(frame.clusterTile.z) + here.x;
	uint kind = costs.draws.at[draw.shadowCascade].kind;
	uint depth = floatBitsToUint(gl_FragCoord.z);
	if (kind == kCostSolid)
		atomicMax(pixels.at[pixel].solid, depth);
	else if (kind == kCostCutOut && depth < pixels.at[pixel].solid)
		return;
	else
		atomicAdd(
		    pixels.at[pixel].layers, kind == kCostCutOut    ? 1u
		                             : kind == kCostBlended ? 1u << kOverdrawCutOutBits
		                                                    : 1u << (kOverdrawCutOutBits + kOverdrawBlendedBits));
	if (here == costs.pointer)
	{
		uint number = draw.shadowCascade + 1u;
		uint object = 0u;
#ifndef NO_OBJECT
		object = fragObject;
#endif
		atomicMax(costs.under.draw, (depth & kNearestMask) | (number & ~kNearestMask));
		atomicMax(costs.under.object, (depth & kNearestMask) | object);
	}
}
