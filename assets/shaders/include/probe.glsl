// Rooms lit by probes (docs/rendering.md, "Rooms lit by probes"): the arithmetic of a probe, which holds what arrives at a
// point from every side on two square tiles, each the sphere folded flat (Cigolle et al., "A Survey of Efficient
// Representations for Independent Unit Vectors", JCGT 2014), and of how far each of the eight about a place counts there.
// From Majercik et al., "Dynamic Diffuse Global Illumination with Ray-Traced Irradiance Fields" (JCGT 2019) and "Scaling
// Probe-Based Real-Time Dynamic Global Illumination for Production" (JCGT 2021). Compiled as C++ too (Render::Probes).

#ifndef JETTISON_PROBE_GLSL
#define JETTISON_PROBE_GLSL

// The texels along a side of a probe's tile of light, and of its tile of distances, without the texel of edge about each
// that holds what is over the fold, so that a filtered read is right anywhere; and the tiles in a row of an atlas.
const int kProbeLightSide = 6;
const int kProbeDistanceSide = 14;
const int kProbeEdge = 1;
const int kProbesARow = 64;

// The rays a probe is given in a step of the filling, and how many of them each of a group's invocations traces.
const int kProbeGroup = 64;
const int kProbeRaysEach = 2;
const int kProbeRays = kProbeGroup * kProbeRaysEach;

// How sharply a distance counts for the ways about its ray's: a power of the cosine.
const float kProbeDistanceSharpness = 50.0f;

// Of its rays, the share that meet the backs of things in a probe that stands in a wall, which is not read.
const float kProbeInWall = 0.25f;

// How much nearer the back of something is held to be than it is, so that a probe behind it is not seen past it.
const float kProbeBackNearer = 0.2f;

// How far off a surface it is lit as, in shares of the least step between probes: what a probe knows of how far off a
// wall is is least sure at the wall.
const float kProbeLift = 0.25f;

// How far off the mean of a distance is at the least, in metres: with none, what a flat wall hides has an edge.
const float kProbeUnsure = 0.1f;

// What a probe counts that is straight behind a surface; and the least of all it counts that is taken as it is, under
// which it is soon nothing.
const float kProbeBehind = 0.2f;
const float kProbeCounts = 0.2f;
const float kProbeLeast = 1.0e-6f;

float ProbeSign(float value)
{
	return value < 0.0f ? -1.0f : 1.0f;
}

// Where a direction is on the square of the folded sphere, from -1 to 1 each way.
vec2 ProbeFold(vec3 way)
{
	vec3 on = way / (abs(way.x) + abs(way.y) + abs(way.z));
	if (on.z >= 0.0f)
		return vec2(on.x, on.y);
	return vec2((1.0f - abs(on.y)) * ProbeSign(on.x), (1.0f - abs(on.x)) * ProbeSign(on.y));
}

vec3 ProbeUnfold(vec2 at)
{
	vec3 way = vec3(at.x, at.y, 1.0f - abs(at.x) - abs(at.y));
	if (way.z < 0.0f)
		way = vec3((1.0f - abs(at.y)) * ProbeSign(at.x), (1.0f - abs(at.x)) * ProbeSign(at.y), way.z);
	return normalize(way);
}

// The way a texel of a tile looks, the edge counted in its place: past the square's side lies what is as far within it,
// from the other end of that side.
vec3 ProbeTexelWay(ivec2 texel, int side)
{
	vec2 at = (vec2(texel) - float(kProbeEdge) + 0.5f) / float(side) * 2.0f - 1.0f;
	if (abs(at.x) > 1.0f)
		at = vec2(ProbeSign(at.x) * 2.0f - at.x, -at.y);
	if (abs(at.y) > 1.0f)
		at = vec2(-at.x, ProbeSign(at.y) * 2.0f - at.y);
	return ProbeUnfold(at);
}

// The first texel of a probe's tile in its atlas, the edge's.
ivec2 ProbeTile(uint probe, int side)
{
	return ivec2(int(probe % uint(kProbesARow)), int(probe / uint(kProbesARow))) * (side + 2 * kProbeEdge);
}

// The i-th of a number of ways spread evenly over the sphere, a golden angle apart.
vec3 ProbeRayWay(int ray, int rays)
{
	float height = 1.0f - (2.0f * float(ray) + 1.0f) / float(rays);
	float turn = float(ray) * 2.39996323f;
	float across = sqrt(max(1.0f - height * height, 0.0f));
	return vec3(cos(turn) * across, height, sin(turn) * across);
}

// A way turned by a unit quaternion.
vec3 ProbeTurned(vec4 turn, vec3 way)
{
	vec3 axis = vec3(turn.x, turn.y, turn.z);
	return way + 2.0f * cross(axis, cross(axis, way) + turn.w * way);
}

// The power that ambient occlusion's access is raised to where probes light a surface: their light has the most of an edge's or
// a corner's darkness in it already, and what they are too far apart to know is the rest. Fitted to a path tracer at the
// edges of a white room (docs/rendering.md, "Rooms lit by probes"): whole, a corner lost as much again.
const float kPastProbes = 0.4f;

float AccessPastProbes(float access, float share)
{
	return mix(access, pow(access, kPastProbes), share);
}

// The access left to a surface of so light a colour: what is near it sends on a part of the light it hides, by the surface's own
// colour (Jimenez et al., "Practical Real-Time Strategies for Accurate Indirect Occlusion", 2016, equation 10).
float BouncedAccess(float access, float colour)
{
	float cubed = 2.0404f * colour - 0.3324f;
	float squared = -4.7951f * colour + 0.6417f;
	float once = 2.7552f * colour + 0.6903f;
	return max(access, ((access * cubed + squared) * access + once) * access);
}

// The share of a place so far from a probe that the probe sees, by the mean and the mean square of how far off what it
// meets that way is: the most there can be (Chebyshev's inequality), cubed, for it is kind to what is hidden.
float ProbeSees(vec2 moments, float away)
{
	if (away <= moments.x)
		return 1.0f;
	float variance = max(abs(moments.y - moments.x * moments.x), kProbeUnsure * kProbeUnsure);
	float past = away - moments.x;
	float share = variance / max(variance + past * past, 1.0e-12f);
	return share * share * share;
}

// What a probe counts at a surface, before how near it is: by the cosine of its way to the surface's normal, 0 for what has
// no normal, and how much of the place it sees.
float ProbeCounts(float facing, float sees)
{
	float wrapped = 0.5f * facing + 0.5f;
	float counts = max((wrapped * wrapped + kProbeBehind) * sees, kProbeLeast);
	if (counts < kProbeCounts)
		counts *= counts * counts / (kProbeCounts * kProbeCounts);
	return counts;
}

// How far from its cell's middle a probe is moved at the most, in shares of the step each way; and how near a surface it may
// stand, in shares of the least step, before it is moved off: nearer, all it sees that way is a patch.
const float kProbeMostShift = 0.45f;
const float kProbeClear = 0.2f;

// A probe's shift is held in two half floats, each way one of so many steps either side of none.
const float kProbeShiftSteps = 15.0f;

vec2 ProbeShiftPacked(vec3 shift)
{
	vec3 at = round(clamp(shift / kProbeMostShift, vec3(-1.0f), vec3(1.0f)) * kProbeShiftSteps);
	return vec2(at.x * 2.0f * (kProbeShiftSteps + 1.0f) + at.y, at.z);
}

vec3 ProbeShift(vec2 kept)
{
	float along = 2.0f * (kProbeShiftSteps + 1.0f);
	float first = round(kept.x / along);
	return vec3(first, kept.x - first * along, kept.y) * (kProbeMostShift / kProbeShiftSteps);
}

// The share of its rays that meet backs, past which a probe that was read is not, and under which one that was not is:
// between the two it stays as it was, or one at the edge of it would come and go.
bool ProbeStandsInWall(float backs, bool stood, bool afresh)
{
	const float kSlack = 0.05f;
	return backs > kProbeInWall + (afresh ? 0.0f : stood ? -kSlack : kSlack);
}

// What a round of rays is to do with a probe (Render::ProbeTask): fill it from where it is better moved to, fill it, fill it for
// the last time; ask the same rays as the last that were new, and take on what they bring otherwise; ask new ones beside those,
// for the next to be asked; or ask new ones for the mean that is shown.
const uint kProbeFillsMoving = 0u;
const uint kProbeFills = 1u;
const uint kProbeFillsLast = 2u;
const uint kProbeFollows = 3u;
const uint kProbeAsksBeside = 4u;
const uint kProbeAsksAnew = 5u;

// Past the layers that are read and filled, what a probe holds as its rays were last asked: the mean of all, with how many times
// over it stands on, of the light; and what those rays brought, with their turn. The distances have the two in the one.
const int kProbeMeanLayer = 3;
const int kProbeAskedLayer = 4;

// What the mean of many rays comes to, where some of them brought so much as it was taken and bring so much now: more by as
// much, or less by the same share, so none where they bring none, and just what it was where nothing changed.
float ProbeFollowed(float mean, float asked, float now)
{
	return now < asked ? now * mean / asked : mean + now - asked;
}

// How many times over the rays behind a mean were asked, once it has followed a change: what it followed stands on the last of
// them alone.
float ProbeAskings(float askings, float mean, float now)
{
	return max(askings * (1.0f - abs(now - mean) / max(max(now, mean), 1.0e-6f)), 1.0f);
}

// The light over pi by probes on what faces each way about a surface's normal, as a colour of one luminance that goes straight
// with the way (probe_light.frag): the luminance on what faces no way, its slope along each axis, and red and blue over it.
// Fitted to that on four ways: the normal itself, and three leaning from it a third of a turn apart, by this cosine, but the
// first by one of its own, no more than this.
const float kProbeWayLeans = 0.5f;
const float kProbeWaySideways = 0.8660254f;

// The four, of a normal and the two ways square to it.
vec3 ProbeWay(int index, vec3 normal, vec3 along, vec3 across, float firstLeans)
{
	if (index == 0)
		return normal;
	if (index == 1)
		return normal * firstLeans + along * sqrt(1.0f - firstLeans * firstLeans);
	float aside = index == 2 ? kProbeWaySideways : -kProbeWaySideways;
	return normal * kProbeWayLeans + (across * aside - along * kProbeWayLeans) * kProbeWaySideways;
}

// The luminance as it goes, by what it is on the four.
vec4 ProbeLightOf(vec4 luminance, vec3 normal, vec3 along, vec3 across, float firstLeans)
{
	float past = 2.0f * luminance.x - luminance.z - luminance.w;
	float turned = 1.0f - firstLeans;
	float ahead = (past * turned - luminance.x + luminance.y) /
	              (kProbeWaySideways * turned + sqrt(1.0f - firstLeans * firstLeans));
	float up = past - kProbeWaySideways * ahead;
	float aside = (luminance.z - luminance.w) / (2.0f * kProbeWaySideways * kProbeWaySideways);
	vec3 slope = normal * up + along * ahead + across * aside;
	return vec4(luminance.x - up, slope.x, slope.y, slope.z);
}

const vec3 kProbeLuminance = vec3(0.2126f, 0.7152f, 0.0722f);

vec3 ProbeLightAlong(vec4 light, vec2 colour, vec3 way)
{
	float luminance = max(light.x + dot(vec3(light.y, light.z, light.w), way), 0.0f);
	float green = (1.0f - kProbeLuminance.x * colour.x - kProbeLuminance.z * colour.y) / kProbeLuminance.y;
	return luminance * vec3(colour.x, green, colour.y);
}

// How far apart in depth a pixel and what the half-size light by probes is of may be to be one surface, in pixels' breadths
// of one that is seen face on; and the least cosine it is seen at.
const float kProbeLightReach = 4.0f;
const float kLeastProbeLeaning = 0.05f;

// How far a place is into a box about the middle, in metres, by its nearest side: under 0 outside.
float ProbeInward(vec3 place, vec3 halfSides)
{
	vec3 within = halfSides - abs(place);
	return min(within.x, min(within.y, within.z));
}

// The first of two boxes' share of a place, the one it is deeper in, for how far it is into each: the whole of it but
// within the margin of where it is as deep in both.
float ProbeFirstShare(float first, float second, float margin)
{
	return clamp(0.5f + 0.5f * (first - second) / max(margin, 1.0e-4f), 0.0f, 1.0f);
}

#endif
