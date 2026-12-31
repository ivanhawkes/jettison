// Water's waves (docs/rendering.md, "Water"): what its tiles are (water_waves.comp), how a place on the water lies in one,
// and what comes of the waves too fine to draw. Those are not lost but taken for roughness, so far water neither shimmers
// nor turns to a mirror (Bruneton, Neyret and Holzschuch, "Real-time Realistic Ocean Lighting using Seamless Transitions
// from Geometry to BRDF", 2010).
//
// It is written in the subset of GLSL that GLM also compiles as C++, as post.glsl is, and needs wind.glsl.

#ifndef JETTISON_WATER_GLSL
#define JETTISON_WATER_GLSL

// The waves are summed into so many square tiles, of so many texels a side and waves each.
const uint kWaterTiles = 3u;
const uint kWaterTileTexels = 256u;
const uint kWaterTileWaves = 128u;

// Each tile's size by the longest wave's length, and how far it is turned from the way the waves go, in radians: the sizes
// go into each other no whole times and no two lie alike, so what the three make together does not come round.
const vec3 kWaterTileSizes = vec3(16.0f, 4.6f, 1.37f);
const vec3 kWaterTileTurns = vec3(0.0f, 2.0f, 0.7f);

// Steps of a turn by which the pixels' shares of the finer waves fall far from their neighbours': the plastic number's.
const float kWaterStartStep = 0.75487767f;
const float kWaterScatterStep = 0.56984029f;

// How many pixels are read as one of the waves: fewer, and the finest drawn shimmer as they go.
const float kWaterDrawnBy = 2.0f;

// And of what the water mirrors of the scene. Any finer a wave mirrors an edge by itself, and a tower's side was printed in
// dots (2026-12-30).
const float kWaterMirrorsBy = 3.0f;

// What water reflects face on, by its index of refraction of 1.333, and that.
const float kWaterF0 = 0.02f;
const float kWaterIor = 1.333f;

// What the water mirrors of its surroundings, as the split sum's scale and bias of F0: the Fresnel term alone (Schlick, 1994),
// at the waves drawn. The table for rough surfaces takes the waves too fine to draw for facets that hide each other, and
// far water came out up to a third too dark by it.
vec2 WaterScaleBias(float facing)
{
	float grazing = pow(1.0f - facing, 5.0f);
	return vec2(1.0f - grazing, grazing);
}

// How far the water's rays lean to the waves that turn from the eye, as a slope that way: those reflect the most, and the
// lowest things, which came out too pale with every wave alike (2026-12-31). It is where the middle of the waves'
// slopes moves to when each counts by its Fresnel term, by the cosine the surface is seen at and the slopes' mean square.
float WaterLean(float facing, float rough)
{
	float grazing = 1.0f - clamp(facing, 0.0f, 1.0f);
	float fourth = grazing * grazing * grazing * grazing;
	float grows = 5.0f * (1.0f - kWaterF0) * fourth / (kWaterF0 + (1.0f - kWaterF0) * fourth * grazing);
	return 0.5f * rough * grows;
}

// One of the slopes that waves of a mean square slope have, for a pixel in a turn. Each square of so many pixels a side
// shares them out evenly among its own, for what they mirror to be averaged over it: by a pattern through all the picture
// the water showed a grid of it (2026-12-31). Each square begins anywhere (Jarzynski and Olano, "Hash Functions for GPU
// Rendering", 2020: pcg2d).
vec2 WaterScatter(int x, int y, int side, int turn, float rough)
{
	uvec2 square = uvec2(uint(x / side), uint(y / side)) * 1664525u + 1013904223u;
	square.x += square.y * 1664525u;
	square.y += square.x * 1664525u;
	square ^= square >> 16u;
	square.x += square.y * 1664525u;
	square.y += square.x * 1664525u;
	square ^= square >> 16u;
	float place = float(side * (side * turn + y % side) + x % side);
	float even = fract(float(square.x >> 8u) / 16777216.0f + place * kWaterStartStep);
	float round = kWindTurn * fract(float(square.y >> 8u) / 16777216.0f + place * kWaterScatterStep);
	return sqrt(-rough * log(max(1.0f - even, 1.0e-6f))) * vec2(cos(round), sin(round));
}

// The way a tile lies on the water, as a unit, for waves that go a way in radians from x towards z.
vec2 WaterTileWay(uint tile, float way)
{
	float turned = way + kWaterTileTurns[int(tile)];
	return vec2(cos(turned), sin(turned));
}

// A step along x and z by a tile's own two ways, and one by those along x and z.
vec2 WaterIntoTile(vec2 tileWay, vec2 along)
{
	return vec2(dot(tileWay, along), tileWay.x * along.y - tileWay.y * along.x);
}

vec2 WaterOutOfTile(vec2 tileWay, vec2 along)
{
	return vec2(tileWay.x * along.x - tileWay.y * along.y, tileWay.y * along.x + tileWay.x * along.y);
}

#endif
