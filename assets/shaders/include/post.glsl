// The post passes' arithmetic (docs/rendering-effects.md, "Post-processing" and "Outlines"): a pixel's
// view-space position from the reversed, infinite depth; the ambient obscurance one sample of the
// neighbourhood adds; the bloom chain's filters; the jump flood's choice of the nearer seed; an
// outline's glow over its width; and depth of field's circle of confusion. The passes sample their
// images and call these with what they read.
//
// It is written in the subset of GLSL that GLM also compiles as C++, as clusters.glsl is: no
// swizzles, no out parameters, no struct constructors, float literals with an f suffix. The render
// suite runs it as C++ (render/PostProcess.h).

#ifndef JETTISON_POST_GLSL
#define JETTISON_POST_GLSL

#include "colour.glsl"
#include "constants.glsl"
#include "view.glsl"

// The depth target's stencil bit a post pass reads: Render::kStencilUnprocessed
// (render/PostProcess.h).
const uint kStencilUnprocessed = 4u;

// McGuire's Alchemy estimator as Scalable Ambient Obscurance has it (2011, 2012): each sample Q of the
// view-space surface within a radius of the pixel's P, in a spiral on the screen, occludes it as far
// as Q is above P's tangent plane, falling off with the square of their distance and to nothing at
// the radius. A flat surface occludes nothing, and an inside corner a share that grows towards it.

// The samples a pixel takes, and the turns of the spiral they lie on: a count prime to the pattern
// keeps two of them from lining up.
const int kAoSamples = 12;
const float kAoSpiralTurns = 7.0f;
// What a sample has to be above the tangent plane by, in metres per metre of view depth, before it
// occludes: it keeps a surface's own triangles from darkening it where the depth is quantised.
const float kAoBias = 0.002f;
const float kAoEpsilon = 0.01f;
// The pixels of the 4 x 4 pattern the samples of one differ over.
const int kAoPattern = 16;

// The view-space position of a pixel's centre at a reversed, infinite depth.
vec3 ViewPositionAt(vec2 pixel, float depth, vec2 viewport, vec2 projectionScale, float nearPlane)
{
	return ViewPointAtDepth(
	    pixel + 0.5f, viewport, projectionScale, ViewDepthOfReversed(depth, nearPlane));
}

// The pixels a view-space radius covers on the screen at a view depth: the projection's vertical
// scale is the focal length, in half the viewport's height.
float ScreenRadius(float radius, float viewDepth, float viewportHeight, float verticalScale)
{
	return radius * abs(verticalScale) * 0.5f * viewportHeight / max(viewDepth, 1e-6f);
}

// Where the i-th of a pixel's samples is, as a unit offset times the share of the screen radius it
// reaches: on a spiral of kAoSpiralTurns, turned by the pixel's own angle.
vec3 AoSpiralSample(int index, float angle)
{
	float along = (float(index) + 0.5f) / float(kAoSamples);
	float turn = along * (kAoSpiralTurns * kTwoPi) + angle;
	return vec3(cos(turn), sin(turn), along);
}

// A pixel's place among the sixteen of a 4 x 4 pattern, every one of which differs, so the blur over the
// same 4 x 4 takes the pattern out.
int AoPixelOrder(int x, int y)
{
	int cell = (x & 3) * 4 + (y & 3);
	// A permutation of the sixteen, so neighbours are far apart in angle.
	return (cell * 7 + 3) & 15;
}

// The angle a pixel turns its spiral by.
float AoPixelAngle(int x, int y)
{
	return float(AoPixelOrder(x, y)) * (kTwoPi / float(kAoPattern));
}

// What one sample Q adds to the obscurance of P, whose normal is n, within the radius.
float ObscuranceSample(vec3 p, vec3 n, vec3 q, float radius)
{
	vec3 v = q - p;
	float vv = dot(v, v);
	float falloff = max(radius * radius - vv, 0.0f);
	float above = dot(v, n) - kAoBias * abs(p[2]);
	return falloff * falloff * falloff * max(above / (vv + kAoEpsilon), 0.0f);
}

// How much more a ray that is met keeps out than its share of the light: with the falloff's fifth power
// (AoRayObscurance), what makes a floor before a wall as dark as the screen's samples do, over the
// directions it may be seen from, to 0.022 of the light at the root mean square.
const float kAoRayStrength = 1.7f;

// The share of the light that is left where so much of it is kept out. A little counts in full, and none is
// left only where every ray is met at once, by the same number: taken straight off, it was gone with two
// thirds of them met, and the inside of a coat was black.
float AccessLeft(float keptOut)
{
	return pow(max(1.0f - keptOut / kAoRayStrength, 0.0f), kAoRayStrength);
}

// The share of the ambient light that reaches P, from the sum of its samples' obscurance: 1 with
// nothing about it, towards 0 deep in a corner. Intensity scales how dark the corners go.
float AmbientAccess(float sum, float samples, float radius, float intensity)
{
	float r2 = radius * radius;
	float r6 = r2 * r2 * r2;
	return AccessLeft(sum * intensity * 5.0f / (r6 * samples));
}

// The same share by rays (docs/rendering-effects.md, "Ambient occlusion by rays"), on a device that
// traces them: each of a few from the surface over the half of directions it faces, more of them the
// squarer to it, as the ambient light counts.

// The rays a pixel traces: a best guess until their time is measured.
const int kAoRays = 4;
// How many places round the 4 x 4 pattern each of a pixel's rays is from its last: with the spiral's
// golden angles it turns them a quarter turn apart, where none would leave them all to one side.
const int kAoRayStride = 3;

// The i-th of count offsets in the unit disc: at the square root of its share of them, so they cover
// the disc evenly, a golden angle apart (Vogel's spiral).
const float kGoldenAngle = 2.39996323f;

vec2 DiscSpiral(int index, int count)
{
	float along = sqrt((float(index) + 0.5f) / float(count));
	float turn = float(index) * kGoldenAngle;
	return vec2(cos(turn) * along, sin(turn) * along);
}

// The i-th of a pixel's rays, about a normal along z: one of a set the 4 x 4 pattern shares out, the same
// every frame, so what the blur adds up over it is every ray of the set once. An even disc raised to
// the hemisphere is as dense in each direction as its cosine (Malley's method).
vec3 AoRayDirection(int ray, int x, int y)
{
	int place = (AoPixelOrder(x, y) + ray * kAoRayStride) % kAoPattern;
	vec2 disc = DiscSpiral(ray * kAoPattern + place, kAoRays * kAoPattern);
	return vec3(disc[0], disc[1], sqrt(max(1.0f - dot(disc, disc), 0.0f)));
}

// A direction given about z, about a unit normal in its place. It turns smoothly with the normal but
// about -z, which in view space no surface that is seen has (Frisvad, 2012).
vec3 AoAboutNormal(vec3 direction, vec3 normal)
{
	float a = 1.0f / max(1.0f + normal[2], 1e-4f);
	float b = -normal[0] * normal[1] * a;
	vec3 tangent = vec3(1.0f - normal[0] * normal[0] * a, b, -normal[0]);
	vec3 bitangent = vec3(b, 1.0f - normal[1] * normal[1] * a, -normal[1]);
	return tangent * direction[0] + bitangent * direction[1] + normal * direction[2];
}

// How much of a ray's light what it hits at a distance keeps out: all of it at the surface, falling off to
// nothing at the radius.
float AoRayObscurance(float distance, float radius)
{
	float falloff = max(1.0f - distance * distance / (radius * radius), 0.0f);
	float squared = falloff * falloff;
	return squared * squared * falloff;
}

// The share of the radius within which what a ray hits keeps out at least 0.95 of its light, so that nothing
// nearer need be looked for.
const float kAoNearEnough = 0.1f;

// The share of the ambient light that reaches the surface, from the sum of its rays' obscurance, at the
// intensity AmbientAccess takes.
float AmbientAccessByRays(float sum, float intensity)
{
	return AccessLeft(sum * intensity * kAoRayStrength / float(kAoRays));
}

// The share of the environment's specular light that reaches a surface with an ambient access, by
// Lagarde and de Rousiers' fit (Moving Frostbite to PBR, 2014): a rough surface's lobe is as wide as
// the occlusion and takes all of it, and a smooth one's, looked at square on, slips past it.
float SpecularAccess(float nDotV, float access, float roughness)
{
	float exponent = exp2(-16.0f * roughness - 1.0f);
	return clamp(pow(nDotV + access, exponent) - 1.0f + access, 0.0f, 1.0f);
}

// How much a neighbour of the blur counts beside the pixel, by how far their view depths differ: a
// neighbour across an edge onto another surface does not, so the occlusion keeps to its surface.
const float kAoBlurDepthTolerance = 0.05f;

float AoBlurWeight(float depth, float neighbourDepth)
{
	return max(1.0f - abs(neighbourDepth - depth) / (kAoBlurDepthTolerance * depth), 0.0f);
}

// A texel of the half size in 32 bits: the view depth without its sign and its last nine bits, which are a tenth of a
// pixel's breadth at 1440 lines and 50 degrees, then the access in eight, and in two which of the texel's four pixels it is of.
const uint kAoSeenDepthLost = 9u;
const uint kAoSeenDepthAt = 10u;
const uint kAoSeenAccessAt = 2u;
const uint kAoSeenAccessMost = 255u;

uint AoSeen(float access, float depth, uint picked)
{
	uint kept = floatBitsToUint(depth) >> kAoSeenDepthLost;
	return (kept << kAoSeenDepthAt) | (uint(access * float(kAoSeenAccessMost) + 0.5f) << kAoSeenAccessAt) |
	       picked;
}

float AoSeenDepth(uint seen)
{
	return uintBitsToFloat((seen >> kAoSeenDepthAt) << kAoSeenDepthLost);
}

float AoSeenAccess(uint seen)
{
	return float((seen >> kAoSeenAccessAt) & kAoSeenAccessMost) / float(kAoSeenAccessMost);
}

// Which of the texel's two by two pixels.
ivec2 AoSeenPixel(uint seen)
{
	return ivec2(int(seen & 1u), int((seen >> 1u) & 1u));
}

// How much a texel of the half size counts for a pixel, by how far its surface is off the plane of the pixel's, in the breadths a
// pixel has there. It is never nothing, so that a pixel none lies near, as a wire's, has that of the nearest.
const float kAoSpreadReach = 2.0f;

float AoSpreadWeight(float pixelsOff)
{
	float off = pixelsOff / kAoSpreadReach;
	return 1.0f / (1.0f + off * off * off * off);
}

// Jimenez's chain (Next Generation Post Processing in Call of Duty: Advanced Warfare, 2014): each
// level is the one above it filtered down by thirteen bilinear taps, as five overlapping 4 x 4 boxes,
// and on the way back up each level adds the one below it, filtered up by a tent. The first level
// down weights each box by the inverse of its brightness (Karis), so a pixel far brighter than its
// neighbours, a star or a glint, spreads no more light than a few would.

// The levels below the frame, each half the one above; the last is a thirty-second of the frame.
const int kBloomLevels = 5;

// The taps as Jimenez lays them out, in texels of the level above:
//   a . b . c
//   . j . k .
//   d . e . f
//   . l . m .
//   g . h . i
// The middle box (j k l m) has half the weight, and the four corner boxes, each four of the outer
// taps with e, an eighth each.
float KarisWeight(vec3 colour)
{
	return 1.0f / (1.0f + Luminance(colour));
}

vec3 BloomBox(vec3 a, vec3 b, vec3 c, vec3 d, float weight, bool karis)
{
	vec3 mean = (a + b + c + d) * 0.25f;
	if (karis)
		return mean * (weight * KarisWeight(mean));
	return mean * weight;
}

// The thirteen taps filtered down. With karis, each box is weighted by its brightness and the result
// divided by the weights' sum, so a flat image is kept as it is either way.
vec3 BloomDownsample(
    vec3 a, vec3 b, vec3 c, vec3 d, vec3 e, vec3 f, vec3 g, vec3 h, vec3 i, vec3 j, vec3 k, vec3 l,
    vec3 m, bool karis)
{
	vec3 sum = BloomBox(j, k, l, m, 0.5f, karis) + BloomBox(a, b, d, e, 0.125f, karis) +
	           BloomBox(b, c, e, f, 0.125f, karis) + BloomBox(d, e, g, h, 0.125f, karis) +
	           BloomBox(e, f, h, i, 0.125f, karis);
	if (!karis)
		return sum;
	float weights = 0.5f * KarisWeight((j + k + l + m) * 0.25f) +
	                0.125f * KarisWeight((a + b + d + e) * 0.25f) +
	                0.125f * KarisWeight((b + c + e + f) * 0.25f) +
	                0.125f * KarisWeight((d + e + g + h) * 0.25f) +
	                0.125f * KarisWeight((e + f + h + i) * 0.25f);
	return sum / weights;
}

// The tent the way up filters by, over nine taps a texel of the level below apart: the corners a
// sixteenth, the edges an eighth, the middle a quarter.
vec3 BloomUpsample(
    vec3 topLeft, vec3 top, vec3 topRight, vec3 left, vec3 middle, vec3 right, vec3 bottomLeft,
    vec3 bottom, vec3 bottomRight)
{
	return (topLeft + topRight + bottomLeft + bottomRight) * 0.0625f +
	       (top + left + right + bottom) * 0.125f + middle * 0.25f;
}

// The frame with its bloom: the top level holds every level's light added up, so its mean is it over
// the levels, and the frame keeps the rest of its light, so nothing is brighter for being blurred.
vec3 ApplyBloom(vec3 frame, vec3 bloomTop, float strength)
{
	return frame * (1.0f - strength) + bloomTop * (strength / float(kBloomLevels));
}

// The targeted are glows (Scene::OutlineStyle): the distance from each pixel to the nearest pixel of
// an outlined shape, by Rong and Tan's jump flood (2006). Each step looks at nine pixels a stride
// apart, the stride halving from 16 to 1, and keeps the nearest seed any of them knows of, so a seed
// reaches 31 pixels in five passes.

// A pixel that knows of no seed.
const uint kNoSeed = 65535u;
// The strides, longest first.
const int kFloodSteps = 5;

int FloodStride(int step)
{
	return 16 >> step;
}

// Of two seeds a pixel has been told of, the nearer to it, or the first where they are as near: the
// order the neighbours are looked at in is fixed, so the answer is the same every frame.
uvec2 NearerSeed(uvec2 pixel, uvec2 best, uvec2 candidate)
{
	if (candidate[0] == kNoSeed)
		return best;
	if (best[0] == kNoSeed)
		return candidate;
	vec2 toBest = vec2(float(best[0]) - float(pixel[0]), float(best[1]) - float(pixel[1]));
	vec2 toCandidate =
	    vec2(float(candidate[0]) - float(pixel[0]), float(candidate[1]) - float(pixel[1]));
	return dot(toCandidate, toCandidate) < dot(toBest, toBest) ? candidate : best;
}

// A glow's strength at a distance in pixels from its shape: full beside it, fading as a square to
// nothing at its width.
float GlowFalloff(float distance, float width)
{
	float left = max(1.0f - distance / max(width, 1.0f), 0.0f);
	return left * left;
}

// An object ID as the depth prepass writes it, a whole number in a float (exact to 2^24): the draw's
// index plus one in the low sixteen bits, 0 past the frame's 65535th, and its outline's index plus one
// in the eight above them, 0 for none.
uint ObjectOutline(float objectId)
{
	return (uint(objectId) >> 16u) & 255u;
}

// Depth of field (a cinematic's, docs/rendering-effects.md, "Depth of field"): a thin lens's circle of
// confusion, the disc a point off the focus blurs to, from its depth. A pass at half the
// frame's size gathers the frame over each pixel's circle, and depth_of_field_mix.frag mixes that over
// the frame by each pixel's own. The lens is a camera's with a full-frame sensor whose focal length gives
// the projection's vertical field of view, stopped down to an f-number, as a cinematographer sets it.

// The sensor's height in metres: a full-frame still camera's, 36 x 24 mm, so an f-number blurs a field
// of view as it does on one.
const float kDofSensorHeight = 0.024f;
// The widest circle gathered, as a radius in pixels of the frame: a point further off the focus is
// drawn with it.
const float kDofMaxRadius = 16.0f;
// The taps a half-size pixel gathers of the four times as many it shares out with its neighbours, on Vogel's
// spiral over its circle, a golden angle apart.
const int kDofSamples = 32;
// The radii in pixels over which a pixel turns from the frame's own to the gathered blur: a circle
// within a pixel is the pixel.
const float kDofSharpRadius = 0.5f;
const float kDofBlurredRadius = 1.5f;
// The farthest focus in metres, Scene::kFarthestFocus, which the render suite holds it to: a focus
// past it, the distance to a far target, is drawn as it, whose circle at infinity is infinity's to
// well under a pixel.
const float kDofFarthestFocus = 1.0e9f;
// The focal length in metres of the projection's vertical scale: the sensor's half-height times it.
float DofFocalLength(float verticalScale)
{
	return 0.5f * kDofSensorHeight * abs(verticalScale);
}

// A lens focused at focus metres, as DofRadius takes it: one a real camera has, which the renderer
// alone draws (Render::Post::LensSupported), so every factor is finite. The thin lens's circle for a
// point at view depth d, f^2 |s - d| / (N (s - f) d) on the sensor, is split into factors: x, f^2 / N
// over the sensor's height in pixels; y, 1 / (s - f); z, s / (s - f).
vec3 DofLens(float fNumber, float focus, float verticalScale, float viewportHeight)
{
	float focal = DofFocalLength(verticalScale);
	float drawn = min(focus, kDofFarthestFocus);
	float beyond = drawn - focal;
	float scale = 0.5f * focal * focal / fNumber / kDofSensorHeight * viewportHeight;
	return vec3(scale, 1.0f / beyond, drawn / beyond);
}

// A pixel's circle from its reversed depth, near / view depth, through the lens: its radius in pixels, above
// 0 behind the focus and below it before. None at the focus, the lens's x times y at infinity, which the
// sky has at depth 0, and growing before the focus, to kDofMaxRadius. The nearer of two is the lesser.
float DofCircle(float depth, float nearPlane, vec3 lens)
{
	return clamp(
	    lens.x * (lens.y - lens.z * (depth / nearPlane)), -kDofMaxRadius, kDofMaxRadius);
}

// How bright what is behind a transparent draw is taken to be, in the display's whites, for how much of the
// pixel's light is the draw's own: middle grey, which the exposure keeps a frame about.
const float kDofLightBehind = 0.18f;

// How much a transparent draw counts towards its pixel's circle, from 0 to 1, by the light it adds and how
// much it hides of what is behind it: the more of its cover and its share of the light, so that a flame,
// which hides nothing, and a highlight on clear glass count, and the clear glass about it does not.
float DofLayerCounts(float light, float cover)
{
	float added = clamp(light, 0.0f, kMostRadiance);
	return max(clamp(cover, 0.0f, 1.0f), added / (added + kDofLightBehind));
}

// How much of a pixel has to be what is laid over it for any of its circle to be that one's, and for all of
// it: one colour is blurred by one circle, so what is mostly seen through a pane is blurred as itself.
const float kDofLayerLeast = 0.25f;
const float kDofLayerMost = 0.75f;

// The circle of a pixel whose opaque surface is at a depth, with what is laid over it: how much that counts,
// and its depth times as much. Between the two it is as wide as they are by their shares, and not as their
// mean depth's, which would be sharp between smoke before the focus and a wall behind it.
float DofLayeredCircle(float depth, float layerDepth, float layerCounts, float nearPlane, vec3 lens)
{
	float behind = DofCircle(depth, nearPlane, lens);
	float share = smoothstep(kDofLayerLeast, kDofLayerMost, layerCounts);
	if (share <= 0.0f)
		return behind;
	float laid = DofCircle(layerDepth / layerCounts, nearPlane, lens);
	float radius = mix(abs(behind), abs(laid), share);
	return (share > 0.5f ? laid : behind) < 0.0f ? -radius : radius;
}

// How much wider in pixels a near surface's circle is than a pixel's when it spreads over it: by a
// texel of the half-size blur, no wider than the blur's own filtering.
const float kDofNearRadius = 2.0f;
// The side in pixels of the tiles the near field's reach is found by: the widest circle's radius, so what
// reaches a pixel is in its tile or one beside it.
const int kDofTile = 16;

// The i-th tap of one of the four half-size pixels, two by two, that share out the disc's.
vec2 DofDiscSample(int index, int place)
{
	return DiscSpiral(index * 4 + place, kDofSamples * 4);
}

// How far apart, in half-size pixels, the three by three samples lie whose mean the mix takes of a blur of this radius: as
// wide as the gaps between its taps, so a small bright light is a filled disc and not the taps that found it, and no
// wider than the four that share them out where the circle is small, whose edges it would soften.
const float kDofFillLeast = 0.5f;
const float kDofFillMost = 1.5f;
float DofFillSpread(float radius)
{
	return clamp(radius / kDofMaxRadius * kDofFillMost, kDofFillLeast, kDofFillMost);
}

// How far a surface's circle reaches a pixel a distance from it, in pixels, softened over a pixel.
float DofReaches(float radius, float distance)
{
	return clamp(radius - distance + 1.0f, 0.0f, 1.0f);
}

// How much of a pixel of the four a half-size one stands for is taken with the nearest of them, by their circles.
float DofAlike(float circle, float nearest)
{
	return clamp(1.0f - (circle - nearest) / kDofNearRadius, 0.0f, 1.0f);
}

// The share of the gathered blur in a pixel of the frame with a circle of this radius.
float DofBlend(float radius)
{
	return clamp(
	    (radius - kDofSharpRadius) / (kDofBlurredRadius - kDofSharpRadius), 0.0f, 1.0f);
}

// Whether a gather's tap of a circle spreads its surface's blur over the pixel of another, as a lens spreads a near
// surface's over all that is behind it: it is before the focus and nearer than the pixel by more than
// kDofNearRadius, so a surface's own slope, whose circle changes little from pixel to pixel, is gathered as the
// pixel's own.
bool DofSpreads(float tapCircle, float circle)
{
	return tapCircle < min(circle, 0.0f) - kDofNearRadius;
}

// How much of the pixel a spreading tap covers, of kDofSamples taps over a circle of radius reach: its
// surface spreads each of its pixels over its own circle, so a tap, which stands for reach^2 / samples
// of the circle's area over pi, covers (reach / tapRadius)^2 / samples of the pixel where it reaches.
float DofNearCover(float tapRadius, float distance, float reach)
{
	float scale = reach / tapRadius;
	return DofReaches(tapRadius, distance) * scale * scale / float(kDofSamples);
}

// Motion blur (docs/rendering-effects.md, "Motion blur"): a surface's sweep is how far it goes on the screen in half the
// time the shutter is open, in pixels, so it is seen from one sweep behind where it is drawn to one ahead.

// The rows of tiles the frame has, by which what passes over a pixel is found. A tile is as wide as the longest
// sweep there is, so that what reaches a pixel is in its tile or one beside it.
const int kSweepRows = 32;
// The taps along a pixel's own sweep and as many along its tile's, of the four times as many it shares out with its
// neighbours.
const int kSweepTaps = 8;
const int kSweepTurns = 4;
// How much nearer than another a surface is, as a share of its distance, to be another surface at all, and to be so
// for certain; and how unlike their sweeps are, in pixels, for it to matter: what moves together is blurred together,
// as the picture it is.
const float kSweepLevel = 0.005f;
const float kSweepNearer = 0.02f;
const float kSweepAlike = 0.5f;
const float kSweepUnlike = 1.5f;

// The side of a tile in half-size pixels, for a frame of this height, and with it twice that in pixels.
int SweepTile(int height)
{
	return max((height + 2 * kSweepRows - 1) / (2 * kSweepRows), 1);
}

// The sweep of what moved so far over the frame, its shutter open for this share of it, no longer than most.
vec2 SweepOf(vec2 motion, float shutter, float most)
{
	vec2 sweep = motion * (0.5f * shutter);
	float far = length(sweep);
	return far > most ? sweep * (most / far) : sweep;
}

// A reversed depth as the sweeps keep it, in a half float: its root, which has as many digits a hundred kilometres off.
float SweepDepth(float depth)
{
	return sqrt(max(depth, 0.0f));
}

// Whether a tap is of something before the pixel that moves apart from it, from 0 to 1, by the sweep and the depth
// (SweepDepth) of each. The sky's depth is 0.
float SweepBefore(vec3 tap, vec3 here)
{
	float nearer = tap.z * tap.z / max(here.z * here.z, 1e-12f) - 1.0f;
	float unlike = length(vec2(tap.x - here.x, tap.y - here.y));
	return clamp((nearer - kSweepLevel) / (kSweepNearer - kSweepLevel), 0.0f, 1.0f) *
	       clamp((unlike - kSweepAlike) / (kSweepUnlike - kSweepAlike), 0.0f, 1.0f);
}

// Whether two are of one surface, or move as one.
float SweepTogether(vec3 a, vec3 b)
{
	return (1.0f - SweepBefore(a, b)) * (1.0f - SweepBefore(b, a));
}

// Which of the four shares of the taps a half-size pixel takes: along a row, and down a column, any four have each.
int SweepTurn(int x, int y)
{
	return (x + 2 * y + ((y & 2) >> 1)) & 3;
}

// How much of a sweep of this length its taps leave between them, each as wide as the two pixels it is the mean of:
// none up to eight pixels each way. So far are the four shares of the taps spread.
float SweepGaps(float sweep)
{
	return clamp(1.0f - float(kSweepTaps) / max(sweep, 1e-3f), 0.0f, 1.0f);
}

// Where a tap is on a sweep of this length, from -1 to 1.
float SweepAlong(int tap, int turn, float sweep)
{
	float share = (float(turn) + 0.5f) / float(kSweepTurns) - 0.5f;
	return 2.0f * (float(tap) + 0.5f + share * SweepGaps(sweep)) / float(kSweepTaps) - 1.0f;
}

// How much of the time a pixel is under what a tap found before it, of kSweepTaps taps from one end of reach to the
// other: a surface is over each place it sweeps for as much less of the time as it sweeps further.
float SweepCover(float tapSweep, float distance, float reach)
{
	float over = clamp(tapSweep - distance + 0.5f, 0.0f, 1.0f);
	return over * min(reach / (max(tapSweep, kDofSharpRadius) * float(kSweepTaps)), 1.0f);
}

// Lens flares (docs/rendering-effects.md, "Lens flares"), all at an eighth of the frame's size.

// The display's whites past which light flares, and the most that a pixel's counts as: what it is over the first
// comes towards the second, so that a light flares by how much of it is seen, and a sun not a thousand times a lamp.
const float kFlareLeast = 4.0f;
const float kFlareMost = 64.0f;
// The radius of a ghost, which is the lens's own opening, as a share of the frame's height.
const float kFlareDisc = 0.045f;
const int kFlareDiscTaps = 96;
// How far in from the frame's edge, in such radii, a light begins to flare and flares whole: none of its ghosts is
// cut off, and none goes out at once as the light leaves the frame.
const float kFlareEdgeLeast = 1.0f;
const float kFlareEdgeMost = 3.0f;

// The light of a pixel that flares.
vec3 FlareLight(vec3 colour)
{
	float brightest = min(max(max(colour.x, colour.y), colour.z), kMostRadiance);
	float over = max(brightest - kFlareLeast, 0.0f);
	return colour * (over * kFlareMost / ((over + kFlareMost) * max(brightest, kFlareLeast)));
}

// How much of a light flares, by its place in an image of this size.
float FlareWithin(vec2 at, vec2 size)
{
	float edge = min(min(at.x, size.x - at.x), min(at.y, size.y - at.y)) / (kFlareDisc * size.y);
	return smoothstep(kFlareEdgeLeast, kFlareEdgeMost, edge);
}

// A grade's table is a 3D texture of its entries (render/ColourGrade.h), sampled with the colour on
// the display, encoded sRGB, after the tonemap.

// Where an encoded colour is looked up in a table of `size` entries a side: 0 and 1 at the centres of
// the first and last texels, so the device's trilinear filter interpolates between the entries, as
// Render::SampleLut does, and never into the clamp beyond them.
vec3 LutCoordinate(vec3 encoded, float size)
{
	return (clamp(encoded, 0.0f, 1.0f) * (size - 1.0f) + 0.5f) / size;
}

#endif
