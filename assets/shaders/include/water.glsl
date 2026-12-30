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

const float kWaterGravity = 9.81f;

// How much of a wave is left to be drawn by how much of its turn a pixel spans: at half a turn next to none.
const float kWaterFade = 20.0f;

// What water reflects face on, by its index of refraction of 1.333, and that.
const float kWaterF0 = 0.02f;
const float kWaterIor = 1.333f;

struct WaterSurface
{
	// How steep the surface is along x and z.
	vec2 slope;
	// The mean square slope of the waves too fine to draw, which is the square of GGX's alpha they make.
	float fine;
};

// The surface at a place in metres, a pixel of which spans across and down, by the longest wave's length in metres, the
// root mean square slope of them all and the way they go in radians from x towards z; turn: how far the slow turn is
// round, from nought to one.
WaterSurface WaterAt(vec2 place, vec2 across, vec2 down, float longest, float steepness, float way, float turn)
{
	WaterSurface surface;
	surface.slope = vec2(0.0f);
	surface.fine = 0.0f;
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
		surface.slope += along * (steep * drawn * sin(phase));
		surface.fine += 0.5f * steep * steep * (1.0f - drawn * drawn);
		turns /= kWaterShorter;
	}
	return surface;
}

#endif
