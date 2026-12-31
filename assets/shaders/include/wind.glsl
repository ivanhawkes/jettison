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

// How many seconds the slow turn takes, by which trees swing and water's waves go.
const float kTreeTurn = 24.0f;

// And the longer one water's swell goes by, that no long shot shows it come round.
const float kSwellTurn = 600.0f;

// The field at one moment, xy: its place under the camera, in gusts, from nought to kWindCells; z: how far the
// flutter is through its turn, from nought to one; w: the wind's speed in metres a second.
struct Wind
{
	vec4 moment;
	// xy: the way it blows, along x and z, of unit length; z: how far trees are through their slowest turn, from
	// nought to one, which goes by their own weight and not by the wind; w: how far the swell is through kSwellTurn.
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

// A tree in the wind (docs/rendering.md, "Trees"): one rule of a place in it, which every vertex asks, whatever part it
// is of, so nothing comes apart. The whole leans by its height, and a limb swings by how far it is from the trunk.
// Metres a tree gives at its first metre, to a metre a second.
const float kTreeLean = 6.0e-4f;
const float kLimbSwing = 1.3e-3f;
// The same for a leaf, from its branch's root out to kFlutterFull metres of it.
const float kLeafFlutter = 1.8e-3f;
const float kFlutterFull = 0.4f;

// How many times each swings in trees' slowest turn: whole numbers, or it would jump as the turn comes round.
const float kLeanTurns = 5.0f;
const float kLeanTurnsToo = 7.0f;
const float kSlowLimbTurns = 11.0f;
const float kQuickLimbTurns = 17.0f;
const float kLeafTurns = 3.0f;
// And how many times a branch's leaves flutter up and fall still again, in the slowest.
const float kStirTurns = 13.0f;

// The wind at a tree.
struct TreeWind
{
	// How far a metre up squared leans, along x and z, and how far a metre out squared swings.
	vec2 lean;
	float swing;
	float flutter;
	// Turns of its own: trees', by which its limbs swing, the leaves', and what sets it apart from its neighbours.
	float slow;
	float quick;
	float own;
};

// At a tree whose foot is there by x and z. Own sets it apart from its neighbours, any number; still is nought where
// it is too small on the screen for its sway to be seen, and one near by.
TreeWind TreeWindAt(vec2 foot, float own, float still, Wind wind)
{
	// It is slower to give than the grass at its foot: to the gust there and the one it stands in half of.
	vec2 way = vec2(wind.way.x, wind.way.y);
	float gust =
	    0.5f * (GustAt(foot, wind.moment) + GustAt(foot - way * (0.5f * kGustSize), wind.moment));
	float push = still * wind.moment.w * mix(kLull, 1.0f, gust);
	float slow = wind.way.z * kWindTurn;
	float along =
	    1.0f + 0.35f * sin(slow * kLeanTurns + own) + 0.2f * sin(slow * kLeanTurnsToo + own * 1.7f);
	float aside = 0.3f * sin(slow * kLeanTurnsToo + own * 2.3f);
	TreeWind tree;
	tree.lean = (way * along + vec2(-way.y, way.x) * aside) * (push * kTreeLean);
	tree.swing = push * kLimbSwing;
	tree.flutter = push * kLeafFlutter;
	tree.slow = slow;
	tree.quick = wind.moment.z * kWindTurn;
	tree.own = own;
	return tree;
}

// How far a place in it is carried, in metres, the place from its foot in metres.
vec3 TreeCarried(vec3 place, TreeWind tree)
{
	float up = max(place.y, 0.0f);
	vec2 lean = tree.lean * (up * up);

	// By the side a limb is on and how high, so that no two swing together and one limb does as a whole. Two
	// turns at once, so that it grows and dies away.
	vec2 side = vec2(place.x, place.z);
	float away = length(side);
	side = side / max(away, 0.01f);
	float phase = tree.own + 2.6f * side.x + 1.9f * side.y + 0.3f * up;
	float quicker = 0.5f + 0.3f * sin(tree.own * 1.3f + 2.1f * side.x - 1.4f * side.y);
	float swing = mix(
	    sin(tree.slow * kSlowLimbTurns + phase), sin(tree.slow * kQuickLimbTurns + phase * 1.4f), quicker);
	float reach = tree.swing * away * away;
	return vec3(
	    lean.x - side.y * reach * 0.5f * swing,
	    reach * swing - dot(lean, lean) / max(2.0f * up, 0.01f),
	    lean.y + side.x * reach * 0.5f * swing);
}

// How far a place in a branch flutters besides, in metres: the place from the branch's root in metres, and what sets
// the branch apart.
vec3 LeafFlutter(vec3 place, float own, TreeWind tree)
{
	float turn = tree.quick * kLeafTurns + own;
	float stir = 0.55f + 0.45f * sin(tree.slow * kStirTurns + own * 1.9f);
	float most = tree.flutter * stir * min(length(place) / kFlutterFull, 1.0f);
	return vec3(
	           sin(turn + 9.0f * place.x + 7.0f * place.z), sin(turn + 8.0f * place.y - 6.0f * place.x + 2.0f),
	           sin(turn - 7.0f * place.z + 9.0f * place.y + 4.0f)) *
	       most;
}

// The most by which what is within a radius of a place is carried apart from it, flutter and all, in metres: what the
// bounds of a tree's meshlets are let out by.
float TreeSlack(vec3 place, float radius, TreeWind tree)
{
	float up = max(place.y, 0.0f) + radius;
	float away = length(vec2(place.x, place.z)) + radius;
	return radius * (3.0f * length(tree.lean) * up + 8.0f * tree.swing * away) + 1.8f * tree.flutter;
}

#endif
