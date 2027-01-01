// What the views of cost draw with (docs/rendering.md, "The views of cost"): cost.frag's constants, by their
// address in the frame block, which only a program built with COSTS declares (frame.glsl), so no lit program knows of
// them. Render's GpuCosts and GpuCostUnder (RendererCosts.cpp).

#ifndef JETTISON_COST_GLSL
#define JETTISON_COST_GLSL

// Render::DebugView's.
const uint kCostTexels = 11u;
const uint kCostTexelsAMetre = 12u;
const uint kCostTexelsEver = 13u;
const uint kCostTriangles = 14u;
const uint kCostTrianglesAMetre = 15u;
const uint kCostLevels = 16u;

// The colours from much less than is right to much more, the right one in the middle.
const uint kCostSteps = 5u;

// A slot's word beside its texture's in the material's block: its repeats a metre as a half float, 0 for one laid by a
// texture coordinate set; the level of its file that is the finest loaded; and for a streamed one, one more than the
// finest levels nothing has wanted in this run.
const uint kCostLoadedShift = 16u;
const uint kCostNeverShift = 20u;
const uint kCostLevelMask = 15u;

// A draw's: its alpha cuts it out; it is drawn by meshlets.
const uint kCostMasked = 1u;
const uint kCostByMeshlets = 2u;

#ifndef __cplusplus
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer CostWords
{
	uvec4 at[];
};

// A draw of the frame's.
struct CostDraw
{
	// How many triangles its finest level has on a square unit of its own space.
	float triangles;
	uint flags;
	// The level of detail it is drawn at, the finest 0, and of how many. Each of its meshlets is at one of its own, by
	// kCostByMeshlets, which comes as gl_PrimitiveID and is added.
	uint level;
	uint levels;
};

layout(buffer_reference, std430, buffer_reference_align = 8) readonly buffer CostDraws
{
	CostDraw at[];
};

// What is at the pointer, for the CPU to read once the frame is done.
layout(buffer_reference, std430, buffer_reference_align = 16) writeonly buffer CostUnder
{
	// One more than the draw's place among those the view drew, 0 for none there.
	uint draw;
	// Its object ID, 0 for one the GPU chose.
	uint object;
	// The texture table's element the amount is of; in the view of levels, how many there are.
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
	CostDraws draws;
	uvec2 unusedToo;
	// What has one level of detail alone.
	vec4 oneLevel;
};

// What a triangle covers of the picture, whose sides are 2, as gl_PrimitiveID's bits: the one number of a triangle's
// that a geometry stage and a mesh stage both hand on. One that reaches behind the eye covers all there is.
int CostTriangle(vec4 a, vec4 b, vec4 c)
{
	const float kWholePicture = 4.0;
	if (min(a.w, min(b.w, c.w)) <= 0.0)
		return floatBitsToInt(kWholePicture);
	vec2 corner = a.xy / a.w;
	vec2 first = b.xy / b.w - corner;
	vec2 second = c.xy / c.w - corner;
	return floatBitsToInt(min(0.5 * abs(first.x * second.y - first.y * second.x), kWholePicture));
}
#endif

#endif
