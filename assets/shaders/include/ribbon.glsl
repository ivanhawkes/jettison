// A ribbon's sides where it turns (docs/rendering-effects.md, "Ribbons"): its emitter's particles are joints, and each part of
// it, from one to the next, is a quad whose ends it shares with its neighbours, so that none is drawn over another at a joint.
//
// Written in the subset of GLSL that GLM also compiles, as particles.glsl is, for the render suite.

#ifndef JETTISON_RIBBON_GLSL
#define JETTISON_RIBBON_GLSL

// How far a side is from its joint at the most, of half the ribbon's width: a square corner's.
const float kRibbonMitre = 1.41421356f;

// Of the shorter part at a joint, how much the inside of a turn may take: under a half, as much of it being the next joint's, so
// the inside edge never runs back past itself, which is a fold. How far under is for a part that goes away from the camera.
const float kRibbonInside = 0.4f;

// Below this share of how far off it is, a hundredth of a pixel or so, a part is seen end on or has no length: it shows no way across
// the view, and is not drawn.
const float kRibbonEndOn = 1.0e-5f;

// Below this, the sine of half a turn is a straight ribbon's.
const float kRibbonStraight = 1.0e-4f;

struct RibbonSides
{
	vec3 left;
	vec3 right;
};

// The joint past one end of a part, for its sides there; the end itself where the ribbon turns back there, more sharply than a
// square corner. The parts that meet there each end square then, where sides they shared would be drawn out to a spike.
vec3 RibbonBeyond(vec3 beyond, vec3 end, vec3 other)
{
	vec3 seen = end / max(length(end), 1.0e-6f);
	return dot(cross(seen, end - beyond), cross(seen, other - end)) < 0.0f ? end : beyond;
}

// The two sides of a ribbon at a joint, from the joints before and after it, or itself where there is none; all from the camera.
// The ribbon faces the camera there, and each side is where the edges of the parts that meet would cross: nearer, on the inside
// of a turn, than they would where the parts are shorter than that. It turns no more sharply than a square corner (RibbonBeyond).
RibbonSides RibbonSidesAt(vec3 before, vec3 at, vec3 after, float halfWidth)
{
	float away = max(length(at), 1.0e-6f);
	vec3 seen = at / away;
	vec3 helper = abs(seen.y) < 0.9f ? vec3(0.0f, 1.0f, 0.0f) : vec3(1.0f, 0.0f, 0.0f);
	vec3 across = normalize(cross(seen, helper));
	vec3 up = cross(across, seen);
	vec2 come = vec2(dot(at - before, across), dot(at - before, up));
	vec2 go = vec2(dot(after - at, across), dot(after - at, up));
	float comes = length(come);
	float goes = length(go);
	float endOn = kRibbonEndOn * away;
	vec2 wayIn = comes > endOn ? come / comes : vec2(0.0f, 0.0f);
	vec2 wayOut = goes > endOn ? go / goes : wayIn;
	if (comes <= endOn)
		wayIn = goes > endOn ? wayOut : vec2(1.0f, 0.0f);
	if (goes <= endOn)
		wayOut = wayIn;

	// Half the turn's cosine and sine, and the way to the left between the two parts' own.
	vec2 middle = vec2(-wayIn.y - wayOut.y, wayIn.x + wayOut.x);
	float halfCos = min(0.5f * length(middle), 1.0f);
	float halfSin = sqrt(max(1.0f - halfCos * halfCos, 0.0f));
	bool leftwards = wayIn.x * wayOut.y - wayIn.y * wayOut.x >= 0.0f;
	vec2 toLeft = middle / (2.0f * halfCos);
	float outer = halfWidth / halfCos;
	bool ends = comes <= endOn || goes <= endOn;
	float inner = ends ? outer : min(outer, kRibbonInside * min(comes, goes) / max(halfSin, kRibbonStraight));
	vec3 left = across * toLeft.x + up * toLeft.y;
	RibbonSides sides;
	sides.left = at + left * (leftwards ? inner : outer);
	sides.right = at - left * (leftwards ? outer : inner);
	return sides;
}

// Twice the area of a triangle as it is seen from the camera, below 0 for its back.
float RibbonFacing(vec3 a, vec3 b, vec3 c)
{
	return dot(cross(c - a, b - a), a);
}

// Whether a part has a way across the view.
bool RibbonShows(vec3 from, vec3 to)
{
	float away = max(length(from), 1.0e-6f);
	return length(cross(from / away, to - from)) > kRibbonEndOn * away;
}

// Whether a part is cut from its first right corner to its second left one: a corner on the inside of a sharp turn lies within the
// rest, and a cut that does not meet it would fold a triangle over.
bool RibbonCutLeft(RibbonSides from, RibbonSides to)
{
	return min(RibbonFacing(from.left, from.right, to.right), RibbonFacing(from.left, to.right, to.left)) <
	       min(RibbonFacing(from.left, from.right, to.left), RibbonFacing(from.right, to.right, to.left));
}

#endif
