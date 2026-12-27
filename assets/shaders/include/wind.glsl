// The scene's wind (docs/rendering.md, "Plants"): one field over the ground, by place and time, that every pass
// which draws what sways takes it from, and for the last frame too, by the same function, so that what moves in it
// has its motion. Gusts are broad soft noise that the wind itself carries along; a flutter is each plant's own.
//
// Places are the frame's render space, metres from the camera, so the field's own place under the camera comes with
// each moment: it wraps every kWindCells gusts, and is worked out in doubles (Render::WindAt).
//
// It is written in the subset of GLSL that GLM also compiles as C++, as post.glsl is.

#ifndef JETTISON_WIND_GLSL
#define JETTISON_WIND_GLSL

// How many metres a gust is across, and after how many of them the field comes round again.
const float kGustSize = 9.0f;
const uint kWindCells = 256u;

// The least of the wind there is between gusts, as a share of it.
const float kLull = 0.35f;

// How much of the wind's push a flutter is.
const float kFlutter = 0.16f;

const float kWindTurn = 6.2831853f;

// The field at one moment, xy: its place under the camera, in gusts, from nought to kWindCells; z: how far the
// flutter is through its turn, from nought to one; w: the wind's speed in metres a second.
struct Wind
{
	vec4 moment;
	// xy: the way it blows, along x and z, of unit length.
	vec4 way;
};

float WindNoise(uint column, uint row)
{
	uint hash = (column % kWindCells) * 374761393u + (row % kWindCells) * 668265263u;
	hash = (hash ^ (hash >> 13u)) * 1274126177u;
	return float((hash ^ (hash >> 16u)) & 0xFFFFu) / 65535.0f;
}

// How strong the gust at a place is, from nought to one.
float GustAt(vec2 place, vec4 moment)
{
	float x = moment.x + place.x / kGustSize + float(kWindCells);
	float z = moment.y + place.y / kGustSize + float(kWindCells);
	float column = floor(x);
	float row = floor(z);
	float across = x - column;
	float down = z - row;
	across = across * across * (3.0f - 2.0f * across);
	down = down * down * (3.0f - 2.0f * down);
	uint left = uint(column);
	uint top = uint(row);
	return mix(
	    mix(WindNoise(left, top), WindNoise(left + 1u, top), across),
	    mix(WindNoise(left, top + 1u), WindNoise(left + 1u, top + 1u), across), down);
}

// How far the wind carries what gives by a metre to a metre a second of it, along x and z, at a place by x and z; own
// is its own share of a turn, from nought to one, by which it flutters apart from its neighbours.
vec2 WindAt(vec2 place, float own, Wind wind)
{
	float push = wind.moment.w * mix(kLull, 1.0f, GustAt(place, wind.moment));
	float turn = (wind.moment.z + own) * kWindTurn;
	float along = push * (1.0f + kFlutter * sin(turn));
	float aside = push * kFlutter * sin(turn * 2.0f + own * kWindTurn);
	return vec2(
	    wind.way.x * along - wind.way.y * aside, wind.way.y * along + wind.way.x * aside);
}

#endif
