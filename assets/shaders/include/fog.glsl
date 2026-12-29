// A volume of fog placed by an artist (docs/rendering.md, "Fog placed by hand"): how thick it is along a straight way, in
// closed form, so that all that is seen through it reads the same fog, to its own depth, and none of it is past its faces.
//
// Written in the subset of GLSL that GLM also compiles: render/Haze.h is this source as C++, which the render suite
// checks against sums over many small steps.

#ifndef JETTISON_FOG_GLSL
#define JETTISON_FOG_GLSL

#include "haze.glsl"

// Render::GpuFog, which PackFog fills.
struct Fog
{
	// The volume's axes, xyz: how many half sides a metre each way is along each, w: the camera's place, from the middle.
	vec4 toBox[3];
	// rgb: the light seen of it where nothing shows through it, in nits; a: the share it stops a metre at its thickest.
	vec4 light;
	// rgb: the share of the sun's and the lamps' light it stops that it sends on; a: 1 for a ball, 0 for a box.
	vec4 albedo;
	// The shares of a box's half sides that it thins over, xyz: to its +X, +Y and +Z faces; a: how uneven it is.
	vec4 edge;
	// xyz: the same to its -X, -Y and -Z faces.
	vec4 edgeOpposite;
	// xyz: half a side along each axis in the billows' radians.
	vec4 billows;
	// xyz: how far the billows have drifted, in the same.
	vec4 drift;
	// The ball about it, xyz: its middle, w: its radius, in render space.
	vec4 about;
};

// What a way meets of one: how thick it is, 0 for none, and the metres along the way it is between.
struct FogSpan
{
	float thickness;
	float enters;
	float leaves;
};

// The most a frame shows (Render::kMostFogs).
const uint kMostFogs = 16u;

// The least share of a half side a box thins over, for a division: a face as good as sharp.
const float kFogLeastEdge = 1.0e-6f;

// Gauss's six places in a stretch, x: how far either side of its middle, in halves of it, y: the weight of each. What is
// let through a box a metre thick comes to within a thousandth of what it is, and 1.7 hundredths at the worst, where a way
// crosses three edges at once; with four places that was 4.6.
const uint kFogPlaces = 3u;
const vec2 kFogPlace[kFogPlaces] = {
    vec2(0.2386191861f, 0.2339569673f), vec2(0.6612093865f, 0.1803807865f), vec2(0.9324695142f, 0.0856622462f)};

// How far from its middle a ball's fog is, on the mean along a way through it, as a uniform one's would be: the billows
// are taken over so much of the way.
const float kFogBallCore = 0.655f;

// The billows: eight waves, xyz: whole numbers of them in the longest's breadth, so that a drift may go round, and w: how
// much each adds. As unlike each other in their ways as eight are, and the shorter the weaker, after the spectrum of
// smoke. Best guesses.
const uint kFogWaves = 8u;
const uint kFogSlowWaves = 4u;
const vec4 kFogWave[kFogWaves] = {vec4(1.0f, 0.0f, 1.0f, 0.60f),   vec4(-1.0f, 1.0f, 0.0f, 0.60f),
                                  vec4(0.0f, 1.0f, -1.0f, 0.60f),  vec4(1.0f, 1.0f, 1.0f, 0.50f),
                                  vec4(2.0f, -1.0f, 1.0f, 0.40f),  vec4(-1.0f, 2.0f, 2.0f, 0.36f),
                                  vec4(3.0f, 1.0f, -2.0f, 0.28f),  vec4(-2.0f, -3.0f, 3.0f, 0.22f)};

// Half a wave's turn under which the mean of it along a way is as good as its middle.
const float kFogShortWave = 1.0e-3f;

vec3 FogPlace(Fog fog, vec3 at)
{
	return vec3(
	    dot(vec3(fog.toBox[0]), at) + fog.toBox[0].w, dot(vec3(fog.toBox[1]), at) + fog.toBox[1].w,
	    dot(vec3(fog.toBox[2]), at) + fog.toBox[2].w);
}

vec3 FogWay(Fog fog, vec3 way)
{
	return vec3(dot(vec3(fog.toBox[0]), way), dot(vec3(fog.toBox[1]), way), dot(vec3(fog.toBox[2]), way));
}

// How many times as thick the billows have it, on the mean between two places along a way.
float FogBillows(Fog fog, vec3 at, vec3 goes, float from, float to)
{
	if (fog.edge.a == 0.0f)
		return 1.0f;
	vec3 middle = (at + goes * (0.5f * (from + to))) * vec3(fog.billows);
	vec3 across = goes * (0.5f * (to - from)) * vec3(fog.billows);
	float sum = 0.0f;
	for (uint wave = 0u; wave < kFogWaves; ++wave)
	{
		// The short ones go twice as fast, so that the billows change shape as they go by.
		vec3 drifted = middle - vec3(fog.drift) * (wave < kFogSlowWaves ? 1.0f : 2.0f);
		vec3 turns = vec3(kFogWave[wave]);
		float over = dot(turns, across);
		sum += kFogWave[wave].w * sin(dot(turns, drifted) + float(wave)) *
		       (abs(over) < kFogShortWave ? 1.0f : sin(over) / over);
	}
	return max(1.0f + fog.edge.a * sum, 0.0f);
}

// How thick a box is at a place in it, of its thickest.
float FogInBox(Fog fog, vec3 place)
{
	vec3 high = clamp((1.0f - place) / max(vec3(fog.edge), vec3(kFogLeastEdge)), vec3(0.0f), vec3(1.0f));
	vec3 low = clamp((1.0f + place) / max(vec3(fog.edgeOpposite), vec3(kFogLeastEdge)), vec3(0.0f), vec3(1.0f));
	vec3 share = high * high * (3.0f - 2.0f * high) * low * low * (3.0f - 2.0f * low);
	return share.x * share.y * share.z;
}

// The metres of the way's thickest that a stretch of it through a box's edge comes to, x, and y, z: those times how far
// along each is and times the square of that.
vec3 FogEdge(Fog fog, vec3 at, vec3 goes, float from, float to)
{
	if (to <= from)
		return vec3(0.0f);
	float middle = 0.5f * (from + to);
	float reach = 0.5f * (to - from);
	vec3 sum = vec3(0.0f);
	for (uint place = 0u; place < kFogPlaces; ++place)
	{
		float off = kFogPlace[place].x * reach;
		float near = middle - off;
		float far = middle + off;
		sum += kFogPlace[place].y * (FogInBox(fog, at + goes * near) * vec3(1.0f, near, near * near) +
		                             FogInBox(fog, at + goes * far) * vec3(1.0f, far, far * far));
	}
	return (to - from) * sum;
}

// A ball's density is the square of 1 less the square of the share of the way out: along a way that is a polynomial.
FogSpan FogAlongBall(Fog fog, vec3 at, vec3 goes, float distance)
{
	float steep = max(dot(goes, goes), 1.0e-20f);
	float nearest = -dot(at, goes) / steep;
	vec3 closest = at + goes * nearest;
	float inside = 1.0f - dot(closest, closest);
	if (inside <= 0.0f)
		return FogSpan(0.0f, 0.0f, 0.0f);
	float reach = sqrt(inside / steep);
	float enters = max(nearest - reach, 0.0f);
	float leaves = min(nearest + reach, distance);
	if (leaves <= enters)
		return FogSpan(0.0f, 0.0f, 0.0f);

	// In shares of half the way through it, where the ends are 1 and the digits are kept.
	float from = (enters - nearest) / reach;
	float to = (leaves - nearest) / reach;
	float whole = inside * inside * reach *
	              ((to - from) - (to * to * to - from * from * from) * (2.0f / 3.0f) +
	               (to * to * to * to * to - from * from * from * from * from) * 0.2f);
	float middle = 0.5f * (enters + leaves);
	float core = 0.5f * (leaves - enters) * kFogBallCore;
	return FogSpan(
	    max(whole, 0.0f) * fog.light.a * FogBillows(fog, at, goes, middle - core, middle + core), enters, leaves);
}

// Whether a way comes to the ball about a fog, which most ways of a frame do not, for a tenth of what the rest costs.
bool MeetsFog(Fog fog, vec3 from, vec3 way, float distance)
{
	vec3 to = vec3(fog.about) - from;
	float along = clamp(dot(to, way), 0.0f, distance);
	vec3 off = to - way * along;
	return dot(off, off) < fog.about.w * fog.about.w;
}

FogSpan FogAlong(Fog fog, vec3 from, vec3 way, float distance)
{
	vec3 at = FogPlace(fog, from);
	vec3 goes = FogWay(fog, way);
	if (fog.albedo.a != 0.0f)
		return FogAlongBall(fog, at, goes, distance);

	// The stretch in the box, and that of it where it is at its thickest, past every face's edge.
	float enters = 0.0f;
	float leaves = distance;
	float thickens = -kHazeFarthest;
	float thins = kHazeFarthest;
	for (int axis = 0; axis < 3; ++axis)
	{
		float along = abs(goes[axis]) < kHazeAlongFace ? kHazeAlongFace : goes[axis];
		float low = (-1.0f - at[axis]) / along;
		float high = (1.0f - at[axis]) / along;
		enters = max(enters, min(low, high));
		leaves = min(leaves, max(low, high));
		low += fog.edgeOpposite[axis] / along;
		high -= fog.edge[axis] / along;
		thickens = max(thickens, min(low, high));
		thins = min(thins, max(low, high));
	}
	if (leaves <= enters)
		return FogSpan(0.0f, 0.0f, 0.0f);

	// A way that is never past every edge is two stretches of edge, met where it comes nearest to it.
	if (thins < thickens)
	{
		thickens = 0.5f * (thickens + thins);
		thins = thickens;
	}
	thickens = clamp(thickens, enters, leaves);
	thins = clamp(thins, enters, leaves);

	// From where it comes in, for the digits of a box far off.
	vec3 start = at + goes * enters;
	float full = thickens - enters;
	float ends = thins - enters;
	vec3 whole = FogEdge(fog, start, goes, 0.0f, full) +
	             vec3(ends - full, (ends * ends - full * full) / 2.0f, (ends * ends * ends - full * full * full) / 3.0f) +
	             FogEdge(fog, start, goes, ends, leaves - enters);
	if (whole.x <= 0.0f)
		return FogSpan(0.0f, 0.0f, 0.0f);

	// The billows over where the fog of the way is: about its mean place, by its spread, as a uniform one's would be.
	float middle = whole.y / whole.x;
	float reach = sqrt(3.0f * max(whole.z / whole.x - middle * middle, 0.0f));
	return FogSpan(
	    whole.x * fog.light.a * FogBillows(fog, start, goes, middle - reach, middle + reach), enters, leaves);
}

#endif
