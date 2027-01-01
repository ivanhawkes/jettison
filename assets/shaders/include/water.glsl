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

// How much of a view from inside water its surface mirrors, by the cosine the view leaves it at, which is nought where it does
// not leave: past the angle whose way out lies along the surface it mirrors all of it.
float WaterMirrorsInside(float leaving)
{
	return kWaterF0 + (1.0f - kWaterF0) * pow(1.0f - clamp(leaving, 0.0f, 1.0f), 5.0f);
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

// The swell: long waves that lift the sheet itself, which the vertices rise and fall by, the ripples lying on it. So many
// fours of waves of no common length, each four a matrix: how far each goes along the swell's way and across it, a unit;
// how many of it there are in the longest's length; and how high it is, by the height from trough to crest of the higher
// waves together, four times their root mean square. And how far round each starts, in turns.
const uint kSwellFours = 4u;
const mat4 kSwellFirst = mat4(
    0.9904f, 0.9419f, 0.9992f, 0.9417f, -0.1383f, 0.3360f, 0.0411f, -0.3366f,
    1.0369f, 1.1276f, 1.2591f, 1.4689f, 0.1158f, 0.1256f, 0.1483f, 0.1049f);
const mat4 kSwellSecond = mat4(
    0.9509f, 0.9930f, 0.8055f, 0.9829f, 0.3094f, -0.1185f, -0.5926f, 0.1843f,
    1.6412f, 1.7950f, 2.0886f, 2.2017f, 0.1282f, 0.1090f, 0.0854f, 0.0967f);
const mat4 kSwellThird = mat4(
    0.9360f, 0.8235f, 0.9999f, 0.7774f, -0.3519f, 0.5673f, -0.0164f, -0.6290f,
    2.4894f, 3.0021f, 3.2916f, 3.4518f, 0.0633f, 0.0541f, 0.0537f, 0.0444f);
const mat4 kSwellFourth = mat4(
    0.9099f, 0.9532f, 0.5693f, 0.9849f, 0.4147f, -0.3022f, 0.8221f, 0.1730f,
    4.1374f, 4.5788f, 5.2411f, 5.7208f, 0.0437f, 0.0399f, 0.0383f, 0.0329f);
const mat4 kSwellStarts = mat4(
    0.6509f, 0.3657f, 0.0375f, 0.0907f, 0.1238f, 0.9477f, 0.9763f, 0.2896f, 0.3085f, 0.5816f, 0.5477f,
    0.2060f, 0.3141f, 0.2998f, 0.2441f, 0.8751f);

// The most the swell rises over its height: every wave at its crest at once.
const float kSwellMost = 1.285f;

const float kWaterGravity = 9.81f;

// The least a swell's longest wave may be, in metres.
const float kLeastSwell = 1.0f;

// The vertices draw a wave that is more than so many times as long as they are apart, and all of it at twice that; the
// pixels light by the rest.
const float kSwellCells = 2.0f;

// The most of the shortest wave's length vertices may be apart to draw every wave whole.
const float kSwellWhole = 0.0437f;

// How a wave's slope dies away as the mean over a length, by the square of that length over its own.
const float kSwellBlur = 0.82f;

mat4 SwellFour(uint four)
{
	return four == 0u   ? kSwellFirst
	       : four == 1u ? kSwellSecond
	       : four == 2u ? kSwellThird
	                    : kSwellFourth;
}

// Swell's x is its height and y its longest wave's length, in metres, and z its way in degrees, from x towards z.
float SwellLongest(vec4 swell)
{
	return max(swell.y, kLeastSwell);
}

vec2 SwellWay(vec4 swell)
{
	return vec2(cos(radians(swell.z)), sin(radians(swell.z)));
}

// How far round the four waves are where the water's place is nought, in turns, each going a whole number of times in
// kSwellTurn; a moment is a share of that.
vec4 SwellRound(uint four, vec4 swell, float moment)
{
	vec4 shorter = SwellFour(four)[2] / SwellLongest(swell);
	return fract(
	    kSwellStarts[int(four)] -
	    round(sqrt(kWaterGravity / kWindTurn * shorter) * kSwellTurn) * moment);
}

// How much of the four waves vertices so far apart draw, by the longest's length.
vec4 SwellDrawn(mat4 waves, float cell)
{
	return clamp(1.0f / (kSwellCells * cell * waves[2]) - 1.0f, vec4(0.0f), vec4(1.0f));
}

// The swell at a place on the water by x and z, as vertices so far apart draw it, x: how high it stands, in metres, yz: how
// steep it is along x and z.
vec3 SwellAt(vec2 place, float cell, vec4 swell, float moment)
{
	float longest = SwellLongest(swell);
	vec2 along = WaterIntoTile(SwellWay(swell), place) / longest;
	float height = 0.0f;
	vec2 falls = vec2(0.0f);
	for (uint four = 0u; four < kSwellFours; ++four)
	{
		mat4 waves = SwellFour(four);
		vec4 around = kWindTurn * fract(
		                              (waves[0] * along.x + waves[1] * along.y) * waves[2] +
		                              SwellRound(four, swell, moment));
		vec4 high = waves[3] * SwellDrawn(waves, cell / longest);
		vec4 steep = kWindTurn * high * waves[2] * sin(around);
		height += dot(high, cos(around));
		falls += vec2(dot(steep, waves[0]), dot(steep, waves[1]));
	}
	vec2 rises = WaterOutOfTile(SwellWay(swell), falls);
	return swell.x * vec3(height, -rises.x / longest, -rises.y / longest);
}

// What the vertices leave a pixel of the four waves' slope, xy: along the swell's way and across it, falling, z: the mean
// square slope of what is too fine for the pixel too. By the four's own rounds, and the place, the pixel's steps across and
// down and the vertices' apart by the longest wave's length. Each is of a swell as high as that.
vec3 SwellLeft(uint four, vec4 rounds, vec2 along, vec2 across, vec2 down, float cell)
{
	mat4 waves = SwellFour(four);
	vec4 drawn = SwellDrawn(waves, cell);
	vec4 around = kWindTurn * ((waves[0] * along.x + waves[1] * along.y) * waves[2] + rounds);
	vec4 acrossIt = (waves[0] * across.x + waves[1] * across.y) * waves[2];
	vec4 downIt = (waves[0] * down.x + waves[1] * down.y) * waves[2];
	vec4 kept = 1.0f / (1.0f + kSwellBlur * (acrossIt * acrossIt + downIt * downIt));
	kept = (1.0f - drawn) * kept * kept;
	vec4 steep = kWindTurn * waves[3] * waves[2];
	vec4 falls = steep * kept * sin(around);
	vec4 whole = steep * (drawn + kept);
	return vec3(
	    dot(falls, waves[0]), dot(falls, waves[1]), 0.5f * (dot(steep, steep) - dot(whole, whole)));
}

// The sheet's vertices with a swell: square rings of cells about the eye, each ring's twice the last's, so many to a side of
// which the inner ring fills the middle half. The first's cells are about so much of the longest wave's length.
const uint kSwellRings = 6u;
const uint kSwellSide = 48u;
const float kSwellCell = 0.04f;

// From how many of its cells off the eye a ring's vertices go over to the next's, and where they have: the least its edge is off.
const float kSwellTurnsFrom = 16.0f;
const float kSwellTurnsTo = 22.0f;

// How far in from the water's edge the swell is whole, in metres: at the edge there is none.
const float kSwellEdge = 4.0f;

// How far out the last ring's edge goes, in metres: past any water.
const float kSwellReach = 1.0e5f;

// Where a corner of a ring, so many cells from its middle, is on the water from the eye's place there: xy, and how far
// apart the vertices are there, z. The rings stand on the water by whole cells, so a vertex keeps its place as the eye moves;
// and those are powers of two of a metre, so two rings have their shared edge to the bit.
vec3 SwellPlace(vec2 corner, uint ring, vec2 eye, float longest)
{
	float cell = exp2(round(log2(kSwellCell * longest)) + float(ring));
	vec2 middle = floor(eye / (2.0f * cell)) * (2.0f * cell);
	vec2 at = corner;
	if (ring > 0u)
	{
		// The ring inside stands by its own cells, and the hole for it moves with it.
		float square = max(abs(corner.x), abs(corner.y));
		at += square == 0.25f * float(kSwellSide) ? (floor(eye / cell) * cell - middle) / cell : vec2(0.0f);
	}
	vec2 place = middle + at * cell;
	vec2 off = abs(place - eye) / cell;
	float turned = clamp(
	    (max(off.x, off.y) - kSwellTurnsFrom) / (kSwellTurnsTo - kSwellTurnsFrom), 0.0f, 1.0f);
	place -= turned * cell * (at - 2.0f * floor(0.5f * at));
	if (ring + 1u == kSwellRings)
	{
		place.x += abs(corner.x) == 0.5f * float(kSwellSide) ? sign(corner.x) * kSwellReach : 0.0f;
		place.y += abs(corner.y) == 0.5f * float(kSwellSide) ? sign(corner.y) * kSwellReach : 0.0f;
	}
	return vec3(place, cell * (1.0f + turned));
}

#endif
