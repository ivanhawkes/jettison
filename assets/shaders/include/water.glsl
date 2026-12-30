// Water's waves (docs/rendering.md, "Water"): a sum of plain waves of falling lengths about one way, each going at the
// speed deep water gives its length, by a place on the water and the scene's slow turn (wind.glsl's Wind). What is too
// fine for a pixel is not lost but taken for roughness, so far water neither shimmers nor turns to a mirror (Bruneton,
// Neyret and Holzschuch, "Real-time Realistic Ocean Lighting using Seamless Transitions from Geometry to BRDF", 2010).
//
// It is written in the subset of GLSL that GLM also compiles as C++, as post.glsl is, and needs wind.glsl.

#ifndef JETTISON_WATER_GLSL
#define JETTISON_WATER_GLSL

const uint kWaterWaves = 14u;

// Each wave's length to the one's before it.
const float kWaterShorter = 0.72f;

// How far to either side of the way they go the waves are spread, in radians: the longest, and the shortest, which go
// nearly every way. Spread alike the shortest lay the sun's glints in rows.
const float kWaterSpread = 0.7f;
const float kWaterShortSpread = 2.6f;

// Steps of a turn by which the waves' ways and starts fall far from their neighbours': the golden ratio's, and the
// plastic number's.
const float kWaterWayStep = 0.61803399f;
const float kWaterStartStep = 0.75487767f;
const float kWaterScatterStep = 0.56984029f;

const float kWaterGravity = 9.81f;

// How much of a wave is left to be drawn by how much of its turn a pixel spans: at half a turn next to none.
const float kWaterFade = 20.0f;

// How many times as broad a wave must be to bend what the water mirrors of the scene as to bend the sky's light. Any finer
// mirrors an edge by itself, and a tower's side was printed in dots (2026-12-30); at two and a half times as broad the
// streaks went too, which made the mirror look washed out.
const float kWaterMirrorsFrom = 1.5f;

// What water reflects face on, by its index of refraction of 1.333, and that.
const float kWaterF0 = 0.02f;
const float kWaterIor = 1.333f;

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

struct WaterSurface
{
	// How steep the surface is along x and z.
	vec2 slope;
	// The mean square slope of the waves too fine to draw, which is the square of GGX's alpha they make.
	float fine;
	// How steep it is by the waves alone that are broad enough to mirror the scene, and the mean square slope of the rest.
	vec2 broad;
	float rough;
};

// The surface at a place in metres, a pixel of which spans across and down, by the longest wave's length in metres, the
// root mean square slope of them all and the way they go in radians from x towards z; turn: how far the slow turn is
// round, from nought to one.
WaterSurface WaterAt(vec2 place, vec2 across, vec2 down, float longest, float steepness, float way, float turn)
{
	WaterSurface surface;
	surface.slope = vec2(0.0f);
	surface.fine = 0.0f;
	surface.broad = vec2(0.0f);
	surface.rough = 0.0f;
	float steep = steepness * sqrt(2.0f / float(kWaterWaves));
	float turns = kWindTurn / longest;
	for (uint index = 0u; index < kWaterWaves; ++index)
	{
		float spread = mix(kWaterSpread, kWaterShortSpread, float(index) / float(kWaterWaves - 1u));
		float angle = way + spread * (2.0f * fract(float(index) * kWaterWayStep) - 1.0f);
		vec2 along = vec2(cos(angle), sin(angle));

		// Whole times in the slow turn, or it would jump as that comes round.
		float times = max(floor(sqrt(kWaterGravity * turns) * kTreeTurn / kWindTurn + 0.5f), 1.0f);
		float phase = turns * dot(along, place) +
		              kWindTurn * (fract(float(index) * kWaterStartStep) - fract(times * turn));
		float spans = turns * max(abs(dot(along, across)), abs(dot(along, down))) / kWindTurn;
		float drawn = exp(-kWaterFade * spans * spans);
		vec2 slope = along * (steep * sin(phase));
		surface.slope += slope * drawn;
		float whole = exp(-kWaterFade * kWaterMirrorsFrom * kWaterMirrorsFrom * spans * spans);
		surface.broad += slope * whole;
		surface.rough += 0.5f * steep * steep * (1.0f - whole * whole);
		surface.fine += 0.5f * steep * steep * (1.0f - drawn * drawn);
		turns /= kWaterShorter;
	}
	return surface;
}

#endif
