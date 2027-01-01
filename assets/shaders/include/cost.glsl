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
const uint kCostOverdraw = 17u;
const uint kCostShadows = 18u;
const uint kCostAlbedo = 19u;
const uint kCostRoughness = 20u;
const uint kCostMetal = 21u;
const uint kCostChecker = 22u;

// What no real surface has, a bit each.
const uint kFaultDark = 1u;
const uint kFaultBright = 2u;
const uint kFaultHalfMetal = 4u;

// What a draw is to the view of overdraw (CostDraw): what lays the depth, what has to ask of each of its pixels whether
// it is there, what is laid over what is behind it, and smoke, fire and the like.
const uint kCostSolid = 0u;
const uint kCostCutOut = 1u;
const uint kCostBlended = 2u;
const uint kCostParticles = 3u;

// A pixel's layers in one word, by what they are.
const uint kOverdrawCutOutBits = 10u;
const uint kOverdrawBlendedBits = 10u;

// A thing's word in the view of what shadows cost: into how many of the sun's maps it is drawn, and why again.
const uint kShadowMapsMask = 7u;
const uint kShadowMapsUnknown = 7u;
const uint kShadowWhyShift = 3u;
const uint kShadowStill = 0u;
const uint kShadowMoved = 1u;
const uint kShadowSunMoved = 2u;

// And where the pointer is, after those, how many lamps' rays the place takes.
const uint kShadowRaysShift = 8u;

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
	// kCostSolid and the rest.
	uint kind;
	// 1 where the wind has it, and its shadow: a tree's part, of what the GPU chose.
	uint sways;
};

layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer CostDraws
{
	CostDraw at[];
};

// What is at the pointer, for the CPU to read once the frame is done.
layout(buffer_reference, std430, buffer_reference_align = 16) buffer CostUnder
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

// What the view of overdraw counts at a pixel: its layers, and the depth of the nearest solid thing there, as its bits.
struct OverdrawPixel
{
	uint layers;
	uint solid;
};

layout(buffer_reference, std430, buffer_reference_align = 8) buffer OverdrawPixels
{
	OverdrawPixel at[];
};

// What the view of shadows' cost is told of each thing, by its object ID, and after them of all that the GPU chose.
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer CostThings
{
	uint at[];
};

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer Costs
{
	vec4 ramp[kCostSteps];
	vec4 unmeasured;
	// x: the amount that is right, as a power of two; y: how many doublings either way the last colours are; z: -1
	// where fewer is more than is wanted, else 1. In the views of a surface's own values, x: under which a colour is
	// blacker than coal; y: over which it is whiter than snow; z, w: from and to, what is half a metal.
	vec4 mark;
	CostWords words;
	CostUnder under;
	// The pixel the pointer is on, past every pixel where it is on none.
	uvec2 pointer;
	uint view;
	uint things;
	CostDraws draws;
	// OverdrawPixels or CostThings, by the view.
	uvec2 more;
	// Whether the frame traces the lamps' shadows.
	uint lampRays;
	uint unused;
	uvec2 unusedToo;
	// What has one level of detail alone.
	vec4 oneLevel;
};

// How bright a surface seen edge on is, of one seen square on: enough for a shape to be told by.
const float kCostEdge = 0.55;

// The colour of an amount that is a share of the way from the least of the scale to the most.
vec3 CostColour(Costs costs, float share)
{
	float step_ = clamp(share, 0.0, 1.0) * float(kCostSteps - 1u);
	uint below = min(uint(step_), kCostSteps - 2u);
	return mix(costs.ramp[below].rgb, costs.ramp[below + 1u].rgb, step_ - float(below));
}

// How far up that scale an amount is, by the view's mark.
float CostShare(Costs costs, float amount)
{
	return 0.5 + 0.5 * costs.mark.z * (log2(max(amount, 1e-20)) - costs.mark.x) / costs.mark.y;
}

uint ShadowThing(Costs costs, uint object, uint number)
{
	uint thing = CostThings(costs.more).at[min(object - 1u, costs.things)];
	return costs.draws.at[number].sways == 0u ? thing
	                                          : (thing & kShadowMapsMask) | kShadowMoved << kShadowWhyShift;
}

// Why a thing's shadow is drawn again, as a colour: a thing that is in no map has none.
vec3 ShadowWhyColour(Costs costs, uint thing)
{
	if ((thing & kShadowMapsMask) == 0u)
		return costs.unmeasured.rgb;
	uint why = thing >> kShadowWhyShift;
	return costs.ramp[why == kShadowMoved ? 4u : why == kShadowSunMoved ? 3u : 0u].rgb;
}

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
