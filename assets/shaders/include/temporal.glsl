// Temporal anti-aliasing's arithmetic (docs/rendering-effects.md, "Temporal anti-aliasing"): where a pixel's
// surface was last frame, and what its history is worth.
//
// It is written in the subset of GLSL that GLM also compiles as C++, as post.glsl is: no swizzles, no out
// parameters, no struct constructors, float literals with an f suffix.

#ifndef JETTISON_TEMPORAL_GLSL
#define JETTISON_TEMPORAL_GLSL

#include "view.glsl"

// The places in a pixel the frames in turn sample it at (Render::TemporalJitter), after which they repeat.
const int kTemporalPhases = 8;

// The most things no longer drawn that a frame is told of (Render::kMostGone).
const int kMostGone = 8;

// The most frames a pixel's history counts as: of a surface that moves across the screen, whose history
// blurs a little each time it is read between texels and so has to be renewed; and of one that is still,
// whose history is read texel for texel, and which has to outlast the phases for their turn not to show.
const float kMovingFrames = 12.0f;
const float kStillFrames = 32.0f;

// The movement, in pixels a frame, from which a history is renewed as a moving one's: what creeps blurs less at
// a time, and the phases' turn shows in it as in what is still.
const float kMovingSpeed = 0.25f;

// Less movement than this, in pixels, is none: what is left of the arithmetic of a still scene.
const float kStillMotion = 1.0f / 256.0f;

// How much nearer, as a share of its distance, what covered a pixel's surface last frame has to have been
// for the history there to be the other's.
const float kUncoveredShare = 0.02f;

// How far from the neighbourhood's mean a history is let be, in its standard deviations: less ghosts
// less, and flickers more.
const float kHistoryDeviations = 1.25f;

// Where a sample is weighed in a pixel's filter, by its distance from the pixel's middle: a Gaussian about
// as wide as a pixel.
const float kReconstructionFalloff = 2.3f;

// How alike two neighbours' brightness is to be one surface's, as a share of the neighbourhood's range.
const float kAlikeShare = 0.35f;

// How far apart, in pixels a frame, things may move for a thin one to be held with what is round it: over a
// turn of the phases, a pixel.
const float kTogetherMotion = 1.0f / float(kTemporalPhases);

// The least range of a neighbourhood's brightness, of 1, for a thin feature to be looked for in it.
const float kLeastThinRange = 0.02f;

// The largest colour a history holds: under a half float's largest, so nothing it adds up is infinite.
const float kMostRadiance = 30000.0f;

// How many times the display's white a light is from which it is averaged as the light it is, not as shown.
const float kGlareBrightness = 1000.0f;

// The motion to a pixel from where last, in clip space, was on the unjittered screen (MotionOf).
vec4 MotionTo(vec4 last, vec2 pixel, vec2 viewport, float depthRatio, float frames)
{
	float lastX = (last.x / last.w * 0.5f + 0.5f) * viewport.x;
	float lastY = (last.y / last.w * 0.5f + 0.5f) * viewport.y;
	vec2 motion = vec2(pixel.x - lastX, pixel.y - lastY);
	if (abs(motion.x) < kStillMotion && abs(motion.y) < kStillMotion)
		motion = vec2(0.0f);
	return vec4(motion.x, motion.y, depthRatio, frames);
}

// How far a surface moved over the last frame, in pixels (x, y), positive to the right and down; the
// view depth it had then over the one it has (z); and how many frames of history it may keep (w), none
// where it was behind the camera. pixel is its place on the unjittered screen, depth the reversed one there;
// moved is how far it moved in render space, then less now; fromView turns view space to render space, and
// lastViewProjection takes the last frame's render space to its unjittered screen.
vec4 MotionOf(
    vec2 pixel, float depth, vec2 viewport, vec2 projectionScale, float nearPlane, mat3 fromView,
    vec3 moved, mat4 lastViewProjection, float frames)
{
	float viewDepth = ViewDepthOfReversed(depth, nearPlane);
	vec3 now = fromView * ViewPointAtDepth(pixel, viewport, projectionScale, viewDepth);
	vec4 last = lastViewProjection * vec4(now + moved, 1.0f);
	if (last.w <= nearPlane)
		return vec4(0.0f);
	return MotionTo(last, pixel, viewport, last.w / viewDepth, frames);
}

// The same for what is infinitely far, the sky: only the camera's turning moves it.
vec4 SkyMotionOf(
    vec2 pixel, vec2 viewport, vec2 projectionScale, mat3 fromView, mat4 lastViewProjection, float frames)
{
	vec3 direction = fromView * ViewPointAtDepth(pixel, viewport, projectionScale, 1.0f);
	vec4 last = lastViewProjection * vec4(direction, 0.0f);
	if (last.w <= 0.0f)
		return vec4(0.0f);
	return MotionTo(last, pixel, viewport, 1.0f, frames);
}

// The same for what a surface mirrors (view.glsl's MirroredBehind), given the surface's own there: a point
// that far behind it along the ray from the camera, which stands still where the surface and the scene
// before it do.
//
// shortcut: what is mirrored is taken to move as the surface it is seen in does, so a thing that moves past a
// still mirror is left to the neighbours to bound; upgrade with the hit's own instance's motion.
vec4 MirroredMotionOf(
    vec2 pixel, float depth, vec4 motion, float behind, vec2 viewport, vec2 projectionScale, float nearPlane,
    mat3 fromView, mat4 lastViewProjection)
{
	float viewDepth = ViewDepthOfReversed(depth, nearPlane);
	vec3 along = ViewPointAtDepth(pixel, viewport, projectionScale, 1.0f);
	vec4 further = lastViewProjection * vec4(fromView * (along * (behind / length(along))), 0.0f);
	float lastW = viewDepth * motion.z;
	vec4 last = vec4(
	    ((pixel.x - motion.x) / viewport.x * 2.0f - 1.0f) * lastW + further.x,
	    ((pixel.y - motion.y) / viewport.y * 2.0f - 1.0f) * lastW + further.y, 0.0f, lastW + further.w);
	if (last.w <= nearPlane)
		return vec4(0.0f);
	return MotionTo(last, pixel, viewport, motion.z, motion.w);
}

// The motion of what is blended over the surface whose depth its pixel has, a strand of hair: told by a ratio of
// depths below 0, for no depth of its own is there to be read with it.
vec4 Overlaid(vec4 motion)
{
	return vec4(motion.x, motion.y, -1.0f, motion.w);
}

bool IsOverlaid(vec4 motion)
{
	return motion.z < 0.0f;
}

// The most frames a history counts as, by how far it moved.
float MostFrames(vec2 motion)
{
	return mix(kStillFrames, kMovingFrames, min(length(motion) / kMovingSpeed, 1.0f));
}

// The reversed depth a surface had last frame, by its motion.
float LastDepth(float depth, float depthRatio)
{
	return depth / max(depthRatio, 1e-6f);
}

// Whether something nearer covered a surface last frame: nearest is the nearest reversed depth of what
// this frame draws, taken back to where it was, at the surface's own last place (temporal_depths.comp).
bool WasCovered(float lastDepth, float nearest)
{
	return nearest * (1.0f - kUncoveredShare) > lastDepth;
}

// A colour's brightness is taken from no bound to under 1 before colours are mixed, so one very bright
// sample is not all of its pixel, and brought back after: Reinhard's curve on the brightest channel.
vec3 Compressed(vec3 colour, float exposure)
{
	float brightest = max(max(colour.x, colour.y), colour.z) * exposure;
	return colour * (exposure / (1.0f + brightest));
}

// What is left under 1 is no less than the largest colour's a history holds, or a sun would come back dimmer.
vec3 Expanded(vec3 colour, float exposure)
{
	float brightest = max(max(colour.x, colour.y), colour.z);
	float least = 1.0f / (1.0f + kMostRadiance * exposure);
	return colour * (1.0f / (exposure * max(1.0f - brightest, least)));
}

// The exposure to compress a neighbourhood's colours by, by its brightest channel: the display's for what the
// display shows, and for what is far past its white next to none, so a light's edge keeps the energy its glare
// is made of. Compressed as the rest is, a tenth of darkness takes nine tenths of a sun.
float CompressionExposure(float brightest, float exposure)
{
	float shown = brightest * exposure;
	return exposure / (1.0f + shown * min(shown / kGlareBrightness, 1.0f));
}

// Luma, orange and green: the axes most of a small neighbourhood's colours lie along, in which a box
// about them is tight.
vec3 LumaChroma(vec3 colour)
{
	return vec3(
	    0.25f * colour.x + 0.5f * colour.y + 0.25f * colour.z, 0.5f * colour.x - 0.5f * colour.z,
	    -0.25f * colour.x + 0.5f * colour.y - 0.25f * colour.z);
}

vec3 FromLumaChroma(vec3 colour)
{
	float base = colour.x - colour.z;
	return vec3(base + colour.y, colour.x + colour.z, base - colour.y);
}

// A history outside the box about centre, half wide each way, brought to its side along the line to the
// centre, so its hue goes towards the neighbourhood's.
vec3 ClipToBox(vec3 history, vec3 centre, vec3 halfSize)
{
	vec3 offset = history - centre;
	vec3 share = abs(offset) / max(halfSize, vec3(1e-5f));
	float furthest = max(max(share.x, share.y), share.z);
	return furthest > 1.0f ? centre + offset / furthest : history;
}

// Whether a neighbour is of the same surface as the middle, by their brightness.
bool Alike(float middle, float neighbour, float range)
{
	return abs(middle - neighbour) < range * kAlikeShare;
}

// Whether most of a pixel's light was laid over what is behind it (view.glsl's LaidOver), a highlight on a
// glass or a spark: the motion there is not its own, so what it leaves is not to be held.
const float kMostlyLaid = 0.5f;
bool MostlyLaid(float alpha, vec3 light)
{
	return alpha - 1.0f > LaidOver(light) * kMostlyLaid;
}

// How many frames of history such a pixel keeps where what is behind the light moves.
const float kLaidFrames = 1.0f;

// How far from the neighbourhood's mean the history of what a refractive surface shows is let be besides, as a
// share of its brightness.
const float kRefractedSlack = 0.15f;

// Whether most of it is a particle's own (view.glsl's PassingLight): what was there a frame before was not the
// same thing, nor will it be a frame after.
bool MostlyPassing(float alpha, vec3 light)
{
	return alpha - 1.0f > LaidOver(light) * (kPassingMark * kMostlyLaid);
}

// Whether the middle of three by three pixels, in rows from the top left, is of something a pixel or less
// across, a strut or a letter's stroke: a surface wider than that has the middle in at least one two by two
// of its own. Its samples fall on such a thing in some frames and miss it in others, so a frame that shows
// none of it says nothing against the history that does. It is brighter than all it is not, or darker than
// all: a slope between two, a highlight's or a shadow's, is not a thin thing, however steep.
bool IsThin(
    float a, float b, float c, float d, float middle, float e, float f, float g, float h, float range)
{
	if (range < kLeastThinRange)
		return false;
	float least = min(min(min(a, b), min(c, d)), min(min(e, f), min(g, h)));
	float most = max(max(max(a, b), max(c, d)), max(max(e, f), max(g, h)));
	if (middle > least + range * kAlikeShare && middle < most - range * kAlikeShare)
		return false;
	bool left = Alike(middle, d, range);
	bool right = Alike(middle, e, range);
	bool above = Alike(middle, b, range);
	bool below = Alike(middle, g, range);
	return !(left && above && Alike(middle, a, range)) && !(right && above && Alike(middle, c, range)) &&
	       !(left && below && Alike(middle, f, range)) && !(right && below && Alike(middle, h, range));
}

// Whether a reversed depth is of one surface with two on opposite sides of it, which rise evenly across a plane.
bool IsLevel(float a, float middle, float b)
{
	return abs(a + b - 2.0f * middle) < 2.0f * kUncoveredShare * middle;
}

// A pixel's age, the whole frames its history counts as, and how much longer it holds a thin feature (hold,
// 1 where it was seen this frame, none a turn of the phases after), in one number a half float holds: the
// hold in eighths, which are its fraction, and half of one more where the feature is painted, a letter or a
// shadow on a surface and no thing of its own.
float PackHistory(float age, float hold, bool painted)
{
	float eighths = clamp(ceil(hold * float(kTemporalPhases)), 0.0f, float(kTemporalPhases) - 1.0f);
	return floor(age) + (eighths + (painted ? 0.5f : 0.0f)) / float(kTemporalPhases);
}

float HistoryAge(float packed)
{
	return floor(packed);
}

float HistoryHold(float packed)
{
	return floor(fract(packed) * float(kTemporalPhases)) / float(kTemporalPhases);
}

bool HistoryPainted(float packed)
{
	return fract(packed * float(kTemporalPhases)) > 0.0f;
}

// The weights of the four texels in a row a Catmull-Rom cubic takes at a fraction past the second: sharper
// than the straight line between two, which would blur a moving history away.
vec4 CatmullRom(float t)
{
	return vec4(
	    t * (-0.5f + t * (1.0f - 0.5f * t)), 1.0f + t * t * (-2.5f + 1.5f * t),
	    t * (0.5f + t * (2.0f - 1.5f * t)), t * t * (-0.5f + 0.5f * t));
}

#endif
