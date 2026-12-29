// Lights with a shape (docs/rendering.md, "Light shapes"): what a ball, a tube or a panel of one brightness sends a
// surface, as the outline a point sees of it: its four corners, or eight or sixteen for a ball's. The light on a matt surface is
// Lambert's sum over the outline's edges, and a highlight the same sum with the outline first bent by the matrix that
// turns a clamped cosine into the lobe: Heitz, Dupuy, Hill and Neubelt, "Real-Time Polygonal-Light Shading with
// Linearly Transformed Cosines", 2016, whose table and whose fit of an edge's angle these are (render/src/LightLobes.h).
//
// It is written in the subset of GLSL that GLM also compiles as C++, as brdf.glsl is: no swizzles, no out
// parameters, no struct constructors, float literals with an f suffix.

#ifndef JETTISON_LIGHT_SHAPES_GLSL
#define JETTISON_LIGHT_SHAPES_GLSL

#include "brdf.glsl"

// The shapes, as the light list's directionType.w carries them (clusters.glsl's LightShape).
const uint kShapeNone = 0u;
const uint kShapeEverydayBall = 1u;
const uint kShapeBall = 2u;
const uint kShapeTube = 3u;
const uint kShapePanel = 4u;

// The outline's first corner in shares of its two half sides, about its middle, and the turn from each to the next, as
// its cosine and sine: a rectangle's, and a figure's of eight sides and one of sixteen, each as large as the disc of
// radius one.
const uint kPanelCorners = 4u;
const vec2 kPanelFirst = vec2(-1.0f, -1.0f);
const vec2 kPanelTurn = vec2(0.0f, 1.0f);
const uint kBallCorners = 8u;
const vec2 kBallFirst = vec2(1.0539074f, 0.0f);
const vec2 kBallTurn = vec2(0.7071068f, 0.7071068f);
const uint kNearBallCorners = 16u;
const vec2 kNearBallFirst = vec2(1.0130016f, 0.0f);
const vec2 kNearBallTurn = vec2(0.9238795f, 0.3826834f);

// From how large a ball is seen, its radius over its distance, its corners would show in a polished floor with eight.
const float kNearBall = 0.04f;

// Nearer than this to a corner, in metres, or along a tube, there is no way to it to speak of.
const float kLeastOutline = 1.0e-6f;

// The smoothest a surface's highlight of a shape is evaluated at: about where the table's first rows are too steep to
// be read between.
const float kMinShapeRoughness = 0.04f;

// The least cosine of a half vector to a view or to a normal that an everyday ball's highlight divides by.
const float kLeastBallCosine = 0.01f;

// What a point sees of a light: from the point to its middle, its two half sides, and its area as it faces. An
// everyday ball has no corners, and is its middle and its area.
struct LightOutline
{
	vec3 middle;
	vec3 across;
	vec3 up;
	vec2 first;
	vec2 turn;
	uint corners;
	float area;
};

// The outline of a shape whose middle is so far from a point: the way its long side lies, unit length, half that side,
// and the half of the other, a panel's, or a tube's or a ball's radius. A panel faces a way; the others whoever looks.
LightOutline OutlineOf(uint shape, vec3 middle, vec3 facing, vec3 along, float halfLength, float halfBreadth)
{
	LightOutline outline;
	outline.middle = middle;
	outline.first = kPanelFirst;
	outline.turn = kPanelTurn;
	outline.corners = kPanelCorners;
	outline.area = 4.0f * halfLength * halfBreadth;
	outline.across = along * halfLength;
	outline.up = cross(along, facing) * halfBreadth;
	if (shape == kShapeEverydayBall)
	{
		outline.corners = 0u;
		outline.area = kPi * halfBreadth * halfBreadth;
	}
	else if (shape == kShapeTube)
	{
		vec3 side = cross(middle, along);
		outline.up = side * (halfBreadth / max(length(side), kLeastOutline));
	}
	else if (shape == kShapeBall)
	{
		float away = max(length(middle), kLeastOutline);
		vec3 way = middle / away;
		vec3 aside = abs(way.y) < 0.9f ? vec3(0.0f, 1.0f, 0.0f) : vec3(1.0f, 0.0f, 0.0f);
		vec3 side = normalize(cross(aside, way));
		outline.across = side * halfBreadth;
		outline.up = cross(way, side) * halfBreadth;
		bool near = halfBreadth > away * kNearBall;
		outline.first = near ? kNearBallFirst : kBallFirst;
		outline.turn = near ? kNearBallTurn : kBallTurn;
		outline.corners = near ? kNearBallCorners : kBallCorners;
		outline.area = kPi * halfBreadth * halfBreadth;
	}
	return outline;
}

// The angle between two ways over its sine, and over a turn, given its cosine (the paper's fit).
float AngleShare(float cosine)
{
	float y = abs(cosine);
	float fit = (0.8543985f + (0.4965155f + 0.0145206f * y) * y) / (3.4175940f + (4.1616724f + y) * y);
	return cosine > 0.0f ? fit : 0.5f / sqrt(max(1.0f - cosine * cosine, 1.0e-7f)) - fit;
}

// An edge's share of Lambert's sum: the angle between its ends, unit vectors, over a turn, along the normal of the
// plane they and the point are in.
vec3 EdgeShare(vec3 from, vec3 to)
{
	return cross(from, to) * AngleShare(dot(from, to));
}

// Where an edge crosses the horizon, one of its ends over it and one under, given their heights: a unit vector.
vec3 HorizonCrossing(vec3 over, float overHeight, vec3 under, float underHeight)
{
	vec3 crossing = under * overHeight - over * underHeight;
	return crossing / max(length(crossing), kLeastOutline);
}

// OutlineShare for an everyday ball, in closed form: a disc that faces the point. Across the horizon, the surface's
// share is the parabola that leaves nothing as the disc sets and meets the whole disc's cosine as it clears.
vec4 DiscShare(LightOutline outline, vec3 up)
{
	float squared = dot(outline.middle, outline.middle);
	float share = outline.area / (kPi * squared + outline.area);
	vec3 way = outline.middle * inversesqrt(max(squared, kLeastOutline * kLeastOutline));
	float cosine = dot(way, up);
	float breadth = sqrt(share);
	if (cosine < breadth)
		cosine = pow(max(cosine + breadth, 0.0f), 2.0f) / (4.0f * breadth);
	return vec4(way * share, share * cosine);
}

// Lambert's sum over an outline bent by a matrix, xyz: its way is where the light comes from on the whole, and its
// length the share it fills of the light a surface facing that way could take, 1 for a sky. w: the share a surface
// whose normal is `up` takes, by the part of the outline over its horizon.
//
// An edge is taken from one end to the other and not between two unit vectors: the edges of what is small or far off
// all but cancel, and a bulb ten metres away would be lost in how those round.
vec4 OutlineShare(LightOutline outline, mat3 bend, vec3 up)
{
	if (outline.corners == 0u)
		return DiscShare(outline, up);
	vec3 middle = bend * outline.middle;
	vec3 across = bend * outline.across;
	vec3 beside = bend * outline.up;
	vec2 at = outline.first;
	vec2 turn = outline.turn;
	vec3 firstCorner =
	    across * (at.x * turn.x + at.y * turn.y) + beside * (at.y * turn.x - at.x * turn.y);
	vec3 lastCorner = firstCorner;
	vec3 last = middle + lastCorner;
	float lastInverse = 1.0f / max(length(last), kLeastOutline);
	float lowest = dot(last, up);
	vec3 sum = vec3(0.0f);
	for (uint index = 0u; index < outline.corners; ++index)
	{
		vec3 corner = across * at.x + beside * at.y;
		vec3 next = middle + corner;
		float nextInverse = 1.0f / max(length(next), kLeastOutline);
		float inverse = lastInverse * nextInverse;
		sum = sum + cross(last, corner - lastCorner) * (inverse * AngleShare(dot(last, next) * inverse));
		lowest = min(lowest, dot(next, up));
		at = vec2(at.x * turn.x - at.y * turn.y, at.y * turn.x + at.x * turn.y);
		lastCorner = corner;
		last = next;
		lastInverse = nextInverse;
	}
	if (lowest >= 0.0f)
		return vec4(sum, max(dot(sum, up), 0.0f));

	// Across the horizon, by the part over it: the edges cut there, and the horizon between the cuts.
	at = outline.first;
	last = middle + firstCorner;
	float lastHeight = dot(last, up);
	float taken = 0.0f;
	vec3 sets = vec3(0.0f);
	vec3 rises = vec3(0.0f);
	for (uint index = 0u; index < outline.corners; ++index)
	{
		vec3 next = middle + across * at.x + beside * at.y;
		float height = dot(next, up);
		if (lastHeight > 0.0f || height > 0.0f)
		{
			vec3 from = normalize(last);
			vec3 to = normalize(next);
			if (height <= 0.0f)
			{
				to = HorizonCrossing(last, lastHeight, next, height);
				sets = to;
			}
			else if (lastHeight <= 0.0f)
			{
				from = HorizonCrossing(next, height, last, lastHeight);
				rises = from;
			}
			taken += dot(EdgeShare(from, to), up);
		}
		at = vec2(at.x * turn.x - at.y * turn.y, at.y * turn.x + at.x * turn.y);
		last = next;
		lastHeight = height;
	}
	return vec4(sum, max(taken + dot(EdgeShare(sets, rises), up), 0.0f));
}

// The way a surface is lit from by a light that fills a share and comes from a way on the whole, given the share the
// surface takes of it by the part over its horizon: raised until its cosine says that. Under the horizon, as it is.
vec3 WayAboveHorizon(vec3 normal, vec3 way, float share, float taken)
{
	float cosine = dot(normal, way);
	vec3 level = way - normal * cosine;
	float breadth = length(level);
	if (taken <= 0.0f || breadth < kLeastOutline)
		return way;
	float raised = min(taken / share, 1.0f);
	return normal * raised + level * (sqrt(1.0f - raised * raised) / breadth);
}

// Where the table holds a lobe's matrix, for a texture of kLtcSide texels a side: by roughness across, and down by the
// root of one less the cosine of the view.
const float kLtcSide = 64.0f;

vec2 LtcCoordinate(float nDotV, float roughness)
{
	vec2 at = vec2(max(roughness, kMinShapeRoughness), sqrt(clamp(1.0f - nDotV, 0.0f, 1.0f)));
	return (at * (kLtcSide - 1.0f) + vec2(0.5f)) / kLtcSide;
}

// LobeShare for an everyday ball, in closed form: how much of GGX's lobe, laid flat over the half vectors' slopes, a disc
// among them takes, which is exact there from the middle of the highlight to the last of its skirts. The mirrored view
// says how broad the disc is the way the normal lies from it, as at a glance it is an ellipse.
float BallLobe(LightOutline outline, vec3 normal, vec3 toViewer, float roughness)
{
	float squared = max(dot(outline.middle, outline.middle), kLeastOutline * kLeastOutline);
	float radiusSquared = outline.area / kPi;
	vec3 way = outline.middle * inversesqrt(squared);
	float nDotL = dot(normal, way);
	if (nDotL <= 0.0f)
		return 0.0f;
	float alpha = max(roughness, kMinShapeRoughness) * max(roughness, kMinShapeRoughness);
	vec3 between = normalize(way + toViewer);
	float vDotH = max(dot(toViewer, between), kLeastBallCosine);
	float nDotH = max(dot(normal, between), kLeastBallCosine);
	vec3 sine = cross(normal, between);
	float slope = dot(sine, sine) / (nDotH * nDotH);

	// How much of the disc is about the mirrored view: all of it within the disc, and less by the square further out. There
	// its slopes are the lobe's middle's, and far out its own middle's.
	vec3 aside = normal * (2.0f * dot(normal, toViewer)) - toViewer - way;
	float radii = dot(aside, aside) * squared / radiusSquared;
	float about = 1.0f / max(radii, 1.0f);
	nDotH = mix(nDotH, 1.0f, about);

	// Both squared: the disc's radius, and the same towards the mirrored view, as at a glance it is an ellipse.
	float breadth = radiusSquared / (4.0f * squared * vDotH * nDotH * nDotH * nDotH);
	float reach = breadth + (slope - breadth * radii) * about;

	// Half of 1 - past / root, where that has digits left and where it has none.
	float past = slope + alpha * alpha - reach;
	float under = 4.0f * alpha * alpha * breadth;
	float root = sqrt(past * past + under);
	float filled = past > 0.0f ? 0.5f * under / (root * (root + past)) : 0.5f - 0.5f * past / root;
	return filled * 4.0f * vDotH / nDotH * nDotL *
	       VisibilitySmithGgx(nDotL, max(dot(normal, toViewer), 0.0001f), alpha);
}

// The share of a GGX lobe, about a normal and seen from a way, that an outline fills, from the table's four numbers, or
// for an everyday ball from the roughness and the light the whole lobe sends back.
float LobeShare(LightOutline outline, vec3 normal, vec3 toViewer, vec4 lobe, float roughness, float albedo)
{
	if (outline.corners == 0u)
		return min(BallLobe(outline, normal, toViewer, roughness) / albedo, 1.0f);
	vec3 level = toViewer - normal * dot(normal, toViewer);
	float breadth = length(level);
	vec3 aside = abs(normal.y) < 0.9f ? vec3(0.0f, 1.0f, 0.0f) : vec3(1.0f, 0.0f, 0.0f);
	vec3 across = breadth > 1.0e-4f ? level / breadth : normalize(cross(aside, normal));
	mat3 bend = mat3(vec3(lobe.x, 0.0f, lobe.y), vec3(0.0f, 1.0f, 0.0f), vec3(lobe.z, 0.0f, lobe.w)) *
	            transpose(mat3(across, cross(normal, across), normal));
	return OutlineShare(outline, bend, vec3(0.0f, 0.0f, 1.0f)).w;
}

// The normal and the roughness a surface's highlight of a shape is evaluated with: skin's two lobes as one between
// them, and an anisotropic one bent as the environment's is.
vec3 ShapeNormal(Surface surface, Lobes lobes, vec3 n, vec3 v)
{
	if ((lobes.mask & kLobeAnisotropy) == 0u)
		return n;
	return AnisotropicBentNormal(
	    n, v, cross(n, lobes.anisotropyDirection), lobes.anisotropy, surface.roughness);
}

float ShapeRoughness(Surface surface, Lobes lobes)
{
	if ((lobes.mask & kLobeSkin) == 0u)
		return surface.roughness;
	return min(
	    surface.roughness * mix(lobes.skinLobeRoughness.x, lobes.skinLobeRoughness.y, lobes.skinLobeMix), 1.0f);
}

// EvaluatePrincipled for a light of a shape, of a brightness of one: the light sent towards v. Its highlights in the
// base and in a coat are the outline's; every other lobe takes the light as from one way, the one it comes from on the
// whole, which `way` is, raised by the horizon (WayAboveHorizon), for a share of the light such a way could bring
// (OutlineShare). The lobes' multiple scattering and skin's diffusion are looked up already, as for a point's light;
// so are the split sum's scale and bias at n.v and the roughness (ShapeRoughness), and the table's numbers there, and
// at the coat's (LtcCoordinate).
vec3 EvaluateShape(
    Surface surface, Lobes lobes, vec3 n, vec3 v, LightOutline outline, vec3 way, float share, vec2 scaleBias,
    vec4 lobe, vec4 coatLobe)
{
	if ((lobes.mask & kLobeHair) != 0u)
		return HairScattering(surface, lobes, v, way) * (kPi * share);
	Lobes rest = lobes;
	rest.energyCompensation = vec3(0.0f);
	rest.mask = lobes.mask & ~kLobeClearcoat;
	vec3 base = EvaluatePrincipled(surface, rest, n, v, way) * (kPi * share);
	vec3 specular = (SpecularF0(surface, lobes) * scaleBias.x + vec3(SpecularF90(surface, lobes) * scaleBias.y)) *
	                lobes.energyCompensation *
	                LobeShare(outline, ShapeNormal(surface, lobes, n, v), v, lobe,
	                          ShapeRoughness(surface, lobes), scaleBias.x + scaleBias.y);
	if ((lobes.mask & kLobeSkin) != 0u)
		specular = specular * mix(1.0f, SkinPoreMasking(dot(lobes.skinNormal, way)) *
		                                    SkinPoreMasking(dot(lobes.skinNormal, v)),
		                          lobes.skinWeight);
	if ((lobes.mask & kLobeSheen) != 0u)
		specular = specular * lobes.sheenScaling;
	base = base + specular;
	if ((lobes.mask & kLobeClearcoat) == 0u)
		return base;
	float coatWeight = lobes.clearcoat * (kDielectricF0 + (1.0f - kDielectricF0) *
	                                                          FresnelWeight(dot(lobes.clearcoatNormal, v)));
	return base * (1.0f - coatWeight) +
	       vec3(coatWeight * LobeShare(outline, lobes.clearcoatNormal, v, coatLobe, lobes.clearcoatRoughness, 1.0f));
}

#endif
