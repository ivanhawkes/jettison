// What the views of cost draw with (docs/rendering.md, "The views of cost"): cost.frag's constants, by their
// address in the frame block, which only a program built with COSTS declares (frame.glsl), so no lit program knows of
// them. Render's GpuCosts and GpuCostUnder (RendererCosts.cpp).

#ifndef JETTISON_COST_GLSL
#define JETTISON_COST_GLSL

// Render::DebugView's.
const uint kCostTexels = 11u;
const uint kCostTexelsAMetre = 12u;
const uint kCostTexelsEver = 13u;

// The colours from much less than is right to much more, the right one in the middle.
const uint kCostSteps = 5u;

// A slot's word beside its texture's in the material's block: its repeats a metre as a half float, 0 for one laid by a
// texture coordinate set; the level of its file that is the finest loaded; and for a streamed one, one more than the
// finest levels nothing has wanted in this run.
const uint kCostLoadedShift = 16u;
const uint kCostNeverShift = 20u;
const uint kCostLevelMask = 15u;

#ifndef __cplusplus
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer CostWords
{
	uvec4 at[];
};

// What is at the pointer, for the CPU to read once the frame is done.
layout(buffer_reference, std430, buffer_reference_align = 16) writeonly buffer CostUnder
{
	// One more than the draw's place among those the view drew, 0 for none there.
	uint draw;
	// Its object ID, 0 for one the GPU chose.
	uint object;
	// The texture table's element the amount is of.
	uint element;
	// Below 0 where there is nothing to measure.
	float amount;
};

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer Costs
{
	vec4 ramp[kCostSteps];
	vec4 unmeasured;
	// x: the amount that is right, as a power of two; y: how many doublings either way the last colours are; z: -1
	// where fewer is more than is wanted, else 1.
	vec4 mark;
	CostWords words;
	CostUnder under;
	// The pixel the pointer is on, past every pixel where it is on none.
	uvec2 pointer;
	uint view;
	uint unused;
};
#endif

#endif
