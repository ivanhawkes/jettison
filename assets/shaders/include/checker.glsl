// The view of the checker (surface_view.glsl), for a lit program's variant built with SHOWS_VIEW: in place of a texture, the
// squares it would be laid as, by the coordinates the program reads it at. Needs frame.glsl and material_block.glsl.

#ifndef JETTISON_CHECKER_GLSL
#define JETTISON_CHECKER_GLSL

#extension GL_EXT_samplerless_texture_functions : require

#include "cost.glsl"

// A square's side, in the texels of the texture's file: 25 cm at 512 texels a metre.
const float kCheckerTexels = 128.0;
const vec3 kCheckerLight = vec3(0.8, 0.77, 0.68);
const vec3 kCheckerDark = vec3(0.06, 0.1, 0.25);

// Of no texture.
const vec3 kCheckerNone = vec3(0.18);

// How much of a square a pixel may cover before its squares begin to run into one colour, and have.
const float kCheckerFadesFrom = 0.3;
const float kCheckerFaded = 0.8;

// An arrow to the texture's top, in every light square: its head's and its stem's half widths, its tip, where the one
// gives way to the other and its foot, down the square.
const float kArrowHead = 0.22;
const float kArrowStem = 0.07;
const float kArrowTip = 0.2;
const float kArrowNeck = 0.5;
const float kArrowFoot = 0.8;

// An empty slot's fallback is a texel.
const int kLeastTexture = 4;

// How many square metres the pixel covers, set before a texture is read; the slot whose checker is shown, and how many
// metres its squares' sides are here, 0 for one that is not laid.
float viewMetres = 0.0;
uint viewSlot = 0u;
float viewSquare = 0.0;

bool ShowsChecker()
{
	return Costs(frame.costs).view == kCostChecker;
}

// A slot's texture as its file has it, however few of its levels are loaded.
ivec2 FileSize(uint slot)
{
	uint word = Costs(frame.costs).words.at[draw.materialOffset + slot / 4u][slot % 4u];
	return textureSize(materialTextures[nonuniformEXT(MaterialTextureIndex(slot))], 0)
	       << ((word >> kCostLoadedShift) & kCostLevelMask);
}

bool HasTexture(uint slot)
{
	ivec2 size = FileSize(slot);
	return max(size.x, size.y) > kLeastTexture;
}

vec4 Checker(uint slot, vec2 uv, vec2 uvDx, vec2 uvDy)
{
	vec2 squares = vec2(FileSize(slot)) / kCheckerTexels;
	vec2 at = uv * squares;
	vec2 atDx = uvDx * squares;
	vec2 atDy = uvDy * squares;
	float covered = abs(atDx.x * atDy.y - atDx.y * atDy.x);
	if (slot == viewSlot && covered > 0.0)
	{
		float side = sqrt(viewMetres / covered);
		viewSquare = viewSquare == 0.0 ? side : min(viewSquare, side);
	}
	vec2 square = floor(at);
	vec2 within = at - square;
	float off = abs(within.x - 0.5);
	bool head = within.y > kArrowTip && within.y < kArrowNeck &&
	            off < kArrowHead * (within.y - kArrowTip) / (kArrowNeck - kArrowTip);
	bool stem = within.y >= kArrowNeck && within.y < kArrowFoot && off < kArrowStem;
	bool light = mod(square.x + square.y, 2.0) == 0.0 && !head && !stem;
	float broad = max(length(atDx), length(atDy));
	float shade = mix(light ? 1.0 : 0.0, 0.5, smoothstep(kCheckerFadesFrom, kCheckerFaded, broad));
	return vec4(mix(kCheckerDark, kCheckerLight, shade), 1.0);
}

#endif
