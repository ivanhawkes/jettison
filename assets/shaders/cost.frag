#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_samplerless_texture_functions : require
#define COSTS

// The views of cost (docs/rendering.md, "The views of cost"): the scene drawn once more over the finished frame, at the
// depths it has, each pixel in the colour of how far what it costs is from what is right.

#include "alpha_test.glsl"
#include "draw.glsl"
#include "frame.glsl"
#include "material.glsl"
#include "mesh_tex_coords.glsl"
#include "view.glsl"

// Its pixels are those the depth test lets through, and what is at the pointer is what is seen there; but what is not
// drawn by meshlets passes a little behind what the frame has, so that what is cut out of it is left out here too.
layout(early_fragment_tests) in;

// Its object ID.
layout(location = 1) flat in uint fragObject;
layout(location = 2) flat in float fragSpread;
layout(location = 0) out vec4 outColor;

// An empty slot's fallback is a texel; nothing so small is worth a colour.
const int kLeastTexture = 4;

// In "ever", how far up the scale of colours a level nothing has wanted is.
const float kNeverStep = 0.25;

const float kUnmeasured = -1.0;

// The picture's, which a triangle's share is of (CostTriangle).
const float kPictureArea = 4.0;

// How bright a surface seen edge on is, of one seen square on: enough for a shape to be told by.
const float kEdge = 0.55;

void main()
{
	Costs costs = Costs(frame.costs);
	CostDraw drawn = costs.draws.at[draw.shadowCascade];
	if ((drawn.flags & kCostMasked) != 0u)
	{
		vec4 texel = MaterialTexture(kAlphaTestBaseColorTexture, MaterialTexCoord(kAlphaTestBaseColorTexture));
		if (!CoversOneSample(MaterialMaskedCoverage(texel, vec4(1.0)), MaterialParameter(kAlphaTestCutoff).xy))
			discard;
	}
	vec3 at = ViewPointAtDepth(
	    gl_FragCoord.xy, frame.clusterTile.zw, vec2(frame.projection[0][0], frame.projection[1][1]),
	    ViewDepthOfReversed(gl_FragCoord.z, frame.clusterDepth.x));

	// The square metres a pixel covers, and how many of each set's squares from 0 to 1.
	vec3 face = cross(dFdx(at), dFdy(at));
	float metres = length(face);
	float squares[8];
	for (uint pair = 0u; pair < 4u; ++pair)
	{
		vec4 across = dFdx(fragTexCoordSets[pair]);
		vec4 down = dFdy(fragTexCoordSets[pair]);
		squares[2u * pair] = abs(across.x * down.y - across.y * down.x);
		squares[2u * pair + 1u] = abs(across.z * down.w - across.w * down.z);
	}

	// Of its textures the one that costs the most.
	float amount = kUnmeasured;
	uint element = 0u;
	if (costs.view == kCostTriangles)
		amount = intBitsToFloat(gl_PrimitiveID) * frame.clusterTile.z * frame.clusterTile.w / kPictureArea;
	else if (costs.view == kCostTrianglesAMetre)
		amount = drawn.triangles / fragSpread;
	else if (costs.view == kCostLevels)
	{
		element = drawn.levels;
		amount = float(drawn.level + ((drawn.flags & kCostByMeshlets) != 0u ? uint(gl_PrimitiveID) : 0u));
	}
	bool textures = costs.view < kCostTriangles;
	for (uint slot = 0u; textures && slot < kMaterialTextureSlots; ++slot)
	{
		uint word = costs.words.at[draw.materialOffset + slot / 4u][slot % 4u];
		float repeats = unpackHalf2x16(word).x;
		uint set = MaterialSlotSet(slot);
		if (repeats == 0.0 && set == kMaterialNoSet)
			continue;
		uint index = MaterialTextureIndex(slot);
		ivec2 size = textureSize(materialTextures[index], 0) << ((word >> kCostLoadedShift) & kCostLevelMask);
		if (max(size.x, size.y) <= kLeastTexture)
			continue;
		float texels = float(size.x) * float(size.y) * (repeats > 0.0 ? repeats * repeats * metres : squares[set]);
		float own = sqrt(texels);
		if (costs.view == kCostTexelsAMetre)
			own = sqrt(texels / max(metres, 1e-20));
		else if (costs.view == kCostTexelsEver)
			own = float((word >> kCostNeverShift) & kCostLevelMask) - 1.0;
		if (own > amount)
		{
			amount = own;
			element = index;
		}
	}

	float share = costs.view == kCostTexelsEver
	                  ? 0.5 + kNeverStep * amount
	                  : 0.5 + 0.5 * costs.mark.z * (log2(max(amount, 1e-20)) - costs.mark.x) / costs.mark.y;
	float step_ = clamp(share, 0.0, 1.0) * float(kCostSteps - 1u);
	uint below = min(uint(step_), kCostSteps - 2u);
	vec3 colour = mix(costs.ramp[below].rgb, costs.ramp[below + 1u].rgb, step_ - float(below));
	if (costs.view == kCostLevels)
		colour = drawn.levels > 1u ? costs.ramp[kCostSteps - 1u - min(uint(amount), kCostSteps - 1u)].rgb
		                           : costs.oneLevel.rgb;
	float facing = abs(dot(face, at)) / max(metres * length(at), 1e-20);
	outColor = vec4((amount < 0.0 ? costs.unmeasured.rgb : colour) * mix(kEdge, 1.0, facing), 1.0);

	if (uvec2(gl_FragCoord.xy) == costs.pointer)
	{
		costs.under.draw = draw.shadowCascade + 1u;
		costs.under.object = fragObject;
		costs.under.element = element;
		costs.under.amount = amount;
	}
}
