// Glossy reflections' arithmetic (docs/rendering.md, "Glossy reflections"): which roughnesses a ray is drawn from
// the surface's lobe for, where in the lobe it goes, what a pixel keeps of what it met, what the frames before are
// worth, and how far the noise that is left is blurred.
//
// It is written in the subset of GLSL that GLM also compiles as C++, as post.glsl is: no swizzles, no out
// parameters, no struct constructors, float literals with an f suffix. What includes it includes soft_shadows.glsl
// first, whose sequence the rays take and whose depths the history is told by.

#ifndef JETTISON_GLOSSY_GLSL
#define JETTISON_GLOSSY_GLSL

// A surface is mirrored whole by one sharp ray up to this share of the roughness its material traces to
// (reflectionRoughness), and from there gives way evenly to the environment's cube, so no line shows where a
// roughness map crosses it; or, where glossy reflections are on, to rays spread over its lobe, which are spread
// as wide as that is from the second share.
const float kMirroredWhole = 0.5f;
const float kLobeWhole = 0.75f;

// From what share of the roughness glossy reflections reach they give way to the cube.
const float kGlossyWhole = 0.75f;

// How broad the cone a ray of a lobe takes in is, as a share of the lobe's own: enough that few dozens of them leave no
// gaps, and little enough that the lobe is no wider for it.
const float kLobeRayBreadth = 0.25f;

// How bright a ray may be, in the display's whites: past it, one that meets a small lamp would be a spark for as long
// as its history holds it.
const float kMostGlossyLight = 16.0f;

// The most frames a history counts as, of a surface still on the screen and of one that moves; and the lobe from
// which it is worth them all: a sharper one has less noise to lose, and more to lose by being read between texels.
const float kStillGlossyFrames = 32.0f;
const float kMovingGlossyFrames = 16.0f;
const float kSteadiedLobe = 0.2f;

// The pixels on a side of a tile that changes are looked for by.
const int kGlossyTile = 8;

// How many times what chance allows the rays about a pixel may be from its history before that is worth less; and how
// many frames it is worth one such square past that. Both are tuned, by the trail a moving thing leaves against the
// noise of a still frame, and it falls steeply: all its frames at 2.75 times, seven at 2.8, one at 3 and none from 3.1.
const float kGlossyChanceDeviations = 2.75f;
const float kGlossyOffFrames = 2.0f;

// That is told by four reads between the tiles about, so far apart in tiles that every place has as many rays by them;
// and how many tiles' rays that is taken to be: by the reads' weights between seven and ten within the frame.
const float kGlossyTilesApart = 1.5f;
const float kGlossyTilesAbout = 8.0f;

// At the frame's edge the reads fall on the same few tiles over again: the share of that there is there along an axis,
// and how much more there is for each tile further in, a line through what the reads' weights come to.
const float kGlossyEdgeTiles = 0.46f;
const float kGlossyTilesInward = 0.4f;

// The least a tile's rays are taken to differ by chance, as a share of their light; and how fast what they were seen to
// is forgotten, as a share a frame.
const float kLeastGlossySpread = 0.02f;
const float kGlossySpreadKept = 0.5f;

// How far apart the blur's taps are at most, in the history's texels, each of which has the light of three; the blur's
// share of the lobe's own breadth on the screen; what of it stays where there is no noise; how wide it is, in pixels,
// at least where there is nothing but; and how much of its light a history is off by, by chance, for that.
const float kGlossyTapStride = 3.0f;
const float kGlossyBlurBreadth = 0.5f;
const float kSettledGlossyBlur = 0.25f;
const float kNoisyGlossyBlur = 8.0f;
const float kNoisyGlossy = 0.25f;

// How unlike two lobes may be to be blurred together or to be one history's, and how far their normals may lean
// apart, by the cosine: alike to the first, and another's from the second.
const float kOtherLobe = 0.15f;
const float kSameGlossyNormal = 0.97f;
const float kOtherGlossyNormal = 0.85f;

// The most of the way to the farthest a reflection is told to be (ReachShare).
const float kMostReachShare = 0.999f;

// And the least. Several rays' is one over the mean of one over theirs, the near ones' the most: an edge is as wide as
// the thing it is of has it, however far what is past it.
const float kLeastReachShare = 0.01f;

// The least of a lobe's reflection worth a ray: under a step of the display's white, whatever it met.
const float kLeastGlossyShare = 1.0f / 255.0f;

// How far a surface's rays are spread towards its whole lobe, given the roughness its material traces sharply to: not
// at all where one sharp ray is right.
float LobeShare(float roughness, float limit)
{
	return smoothstep(kMirroredWhole * limit, kLobeWhole * limit, roughness);
}

// How much of such a lobe is taken from the rays rather than the environment's cube.
float GlossyShare(float roughness, float limit, float reach)
{
	float end = reach * limit;
	if (roughness >= end)
		return 0.0f;
	return 1.0f - smoothstep(kGlossyWhole * end, end, roughness);
}

// How many frames the rays' turns come round in: DiscPlace's places, by every pixel of the largest square a ray is
// traced for.
const int kMostRaySide = 2;
const int kGlossyTurns = kDiscPlaces * kMostRaySide * kMostRaySide;

// Which pixel of its square a ray is of in a frame, of squares of one pixel, or of two by two, where the next is that
// far from the last. The rays' image has a texel for each.
ivec2 TurnOfRay(int turn, int side)
{
	return side == 1 ? ivec2(0) : ivec2(turn & 1, ((turn >> 1) ^ turn) & 1);
}

// A pixel's two shares for DiscPlace: the first PixelShares's, the second spread evenly over each small tile by the
// golden ratio, half a turn on from one tile to the next: that of interleaved gradient noise runs in slanting lines,
// which show in the light of a small lamp on a rough wall, where few of any pixel's rays meet it.
const int kShareTile = 8;

vec2 LobeShares(int x, int y)
{
	int within = (x % kShareTile) * kShareTile + y % kShareTile;
	int tile = (x / kShareTile) ^ (y / kShareTile);
	return vec2(PixelShares(x, y).x, fract(0.61803399f * float(within) + 0.5f * float(tile)));
}

// The normal a ray of the lobe is mirrored about, of those seen from a viewer, for a place in the unit disc (Heitz,
// "Sampling the GGX Distribution of Visible Normals", 2018).
vec3 LobeNormal(vec3 normal, vec3 toViewer, float alpha, vec2 place)
{
	float nDotV = clamp(dot(normal, toViewer), 0.0f, 1.0f);
	vec3 aside = toViewer - normal * nDotV;
	if (dot(aside, aside) < 1e-8f)
		aside = cross(abs(normal.y) < 0.9f ? vec3(0.0f, 1.0f, 0.0f) : vec3(1.0f, 0.0f, 0.0f), normal);
	vec3 along = normalize(aside);
	vec3 across = cross(normal, along);

	// The view stretched as the surface is to a hemisphere, whose disc seen from there is half of it hidden.
	float sine = sqrt(max(1.0f - nDotV * nDotV, 0.0f)) * alpha;
	float scale = 1.0f / max(sqrt(sine * sine + nDotV * nDotV), 1e-6f);
	sine *= scale;
	float cosine = nDotV * scale;
	float share = 0.5f * (1.0f + cosine);
	float up = mix(sqrt(max(1.0f - place.x * place.x, 0.0f)), place.y, share);
	float rise = sqrt(max(1.0f - place.x * place.x - up * up, 0.0f));
	return normalize(
	    along * (alpha * (rise * sine - up * cosine)) + across * (alpha * place.x) +
	    normal * max(rise * cosine + up * sine, 1e-6f));
}

// What such a ray is worth to the lobe: how much of what comes by it the surface's own roughness does not hide.
float LobeWeight(float nDotL, float nDotV, float alpha)
{
	if (nDotL <= 0.0f)
		return 0.0f;
	float squared = alpha * alpha;
	float view = nDotV * nDotV;
	float light = nDotL * nDotL;
	float hidesView = 0.5f * (sqrt(1.0f + squared * (1.0f - view) / max(view, 1e-6f)) - 1.0f);
	float hidesLight = 0.5f * (sqrt(1.0f + squared * (1.0f - light) / light) - 1.0f);
	return (1.0f + hidesView) / (1.0f + hidesView + hidesLight);
}

// How far behind a surface so far away what it mirrors is seen to stand, as a share of the way there from the camera:
// the breadth of a lobe on the screen goes by it, and it means as an average.
float ReachShare(float behind, float away)
{
	return min(behind / max(behind + away, 1e-6f), kMostReachShare);
}

float ReachBehind(float share, float away)
{
	return away * share / (1.0f - share);
}

// How far of that a rough surface's reflection is seen to stand, by the lobe's roughness: a wide lobe is as much a
// colour of the surface as a picture behind it (Lagarde and de Rousiers, "Moving Frostbite to Physically Based
// Rendering", 2014, for the way its light mostly comes).
float FollowedShare(float roughness)
{
	float smoothness = 1.0f - roughness;
	return smoothness * (sqrt(smoothness) + roughness);
}

// A light no brighter than a ray may be, its hue kept.
vec3 BoundRay(vec3 light, float exposure)
{
	float brightest = max(max(light.x, light.y), light.z) * exposure;
	return light * min(1.0f, kMostGlossyLight / max(brightest, 1e-6f));
}

float GlossyLuma(vec3 light)
{
	return 0.25f * light.x + 0.5f * light.y + 0.25f * light.z;
}

// A colour in four bytes, nine bits a channel over one power of two (Vulkan's E5B9G9R9, which nothing can be drawn
// into).
const float kLeastLightPower = -15.0f;
const float kMostLightPower = 16.0f;
const float kMostPackedLight = 65408.0f;

uint PackLight(vec3 light)
{
	vec3 held = clamp(light, vec3(0.0f), vec3(kMostPackedLight));
	float brightest = max(max(held.x, held.y), held.z);
	float power = clamp(
	    floor(log2(max(brightest, 1e-9f))) + 1.0f, kLeastLightPower, kMostLightPower);
	if (floor(brightest * exp2(9.0f - power) + 0.5f) >= 512.0f)
		power += 1.0f;
	vec3 steps = floor(held * exp2(9.0f - power) + 0.5f);
	return uint(steps.x) | (uint(steps.y) << 9) | (uint(steps.z) << 18) |
	       (uint(power - kLeastLightPower) << 27);
}

vec3 UnpackLight(uint packed)
{
	float scale = exp2(float(packed >> 27) + kLeastLightPower - 9.0f);
	return vec3(float(packed & 511u), float((packed >> 9) & 511u), float((packed >> 18) & 511u)) * scale;
}

// A direction in twice so many bits, on an octahedron (Cigolle et al., "A Survey of Efficient Representations for
// Independent Unit Vectors", 2014).
uint PackDirection(vec3 direction, uint bits)
{
	float across = abs(direction.x) + abs(direction.y) + abs(direction.z);
	float x = direction.x / across;
	float y = direction.y / across;
	if (direction.z < 0.0f)
	{
		float folded = (1.0f - abs(y)) * (x < 0.0f ? -1.0f : 1.0f);
		y = (1.0f - abs(x)) * (y < 0.0f ? -1.0f : 1.0f);
		x = folded;
	}
	float most = float((1u << bits) - 1u);
	return uint(clamp(x * 0.5f + 0.5f, 0.0f, 1.0f) * most + 0.5f) |
	       (uint(clamp(y * 0.5f + 0.5f, 0.0f, 1.0f) * most + 0.5f) << bits);
}

vec3 UnpackDirection(uint packed, uint bits)
{
	uint most = (1u << bits) - 1u;
	float x = float(packed & most) / float(most) * 2.0f - 1.0f;
	float y = float((packed >> bits) & most) / float(most) * 2.0f - 1.0f;
	float z = 1.0f - abs(x) - abs(y);
	float folded = max(-z, 0.0f);
	return normalize(vec3(x + (x < 0.0f ? folded : -folded), y + (y < 0.0f ? folded : -folded), z));
}

// What the opaque pass leaves of a pixel whose reflection is to be traced, x: the shaded normal, the roughness and
// whether the surface shows more of the reflection than of its own colour; y: how far off the surface its rays start,
// in metres, and how far they are spread towards the whole lobe (LobeShare), never 0, which says there is none.
const uint kPixelNormalBits = 12u;
const uint kPixelRoughnessShift = 2u * kPixelNormalBits;
const uint kPixelRoughnessSteps = 127u;
const uint kGlossyShown = 1u << 31;
const uint kPixelShareShift = 16u;
const uint kPixelShareSteps = 0xffffu;

uvec2 PackGlossyPixel(vec3 normal, float roughness, bool shown, float lobeShare, float lift)
{
	return uvec2(
	    PackDirection(normal, kPixelNormalBits) |
	        (uint(min(roughness, 1.0f) * float(kPixelRoughnessSteps) + 0.5f) << kPixelRoughnessShift) |
	        (shown ? kGlossyShown : 0u),
	    (packHalf2x16(vec2(lift, 0.0f)) & 0xffffu) |
	        (max(uint(min(lobeShare, 1.0f) * float(kPixelShareSteps) + 0.5f), 1u) << kPixelShareShift));
}

vec3 PixelNormal(uvec2 pixel)
{
	return UnpackDirection(pixel.x, kPixelNormalBits);
}

float PixelRoughness(uvec2 pixel)
{
	return float((pixel.x >> kPixelRoughnessShift) & kPixelRoughnessSteps) / float(kPixelRoughnessSteps);
}

float PixelLobeShare(uvec2 pixel)
{
	return float(pixel.y >> kPixelShareShift) / float(kPixelShareSteps);
}

float PixelLift(uvec2 pixel)
{
	return unpackHalf2x16(pixel.y).x;
}

// The lobe its rays are spread over, as a roughness.
float PixelLobe(uvec2 pixel)
{
	return PixelRoughness(pixel) * sqrt(PixelLobeShare(pixel));
}

// What a history's texel is of: its frames and its surface's depth (PackShadowAge), its lobe and its normal; 0 for
// none.
const uint kSurfaceLobeShift = 16u;
const uint kSurfaceLobeSteps = 63u;
const uint kSurfaceNormalShift = 22u;
const uint kSurfaceNormalBits = 5u;

uint PackGlossySurface(float age, float viewDepth, float lobe, vec3 normal)
{
	return PackShadowAge(age, viewDepth) |
	       (uint(min(lobe, 1.0f) * float(kSurfaceLobeSteps) + 0.5f) << kSurfaceLobeShift) |
	       (PackDirection(normal, kSurfaceNormalBits) << kSurfaceNormalShift);
}

float SurfaceAge(uint surface)
{
	return ShadowAge(surface & 0xffffu);
}

float SurfaceDepth(uint surface)
{
	return ShadowAgeDepth(surface);
}

float SurfaceLobe(uint surface)
{
	return float((surface >> kSurfaceLobeShift) & kSurfaceLobeSteps) / float(kSurfaceLobeSteps);
}

vec3 SurfaceNormal(uint surface)
{
	return UnpackDirection(surface >> kSurfaceNormalShift, kSurfaceNormalBits);
}

// How far two pixels' reflections are of one lobe, by their roughness and normals.
float AlikeLobes(float lobe, vec3 normal, float otherLobe, vec3 otherNormal)
{
	return clamp(2.0f - 2.0f * abs(lobe - otherLobe) / kOtherLobe, 0.0f, 1.0f) *
	       smoothstep(kOtherGlossyNormal, kSameGlossyNormal, dot(normal, otherNormal));
}

// The most frames a history counts as, by its lobe and how far it moved on the screen.
float MostGlossyFrames(float lobe, vec2 motion)
{
	float most = mix(
	    kStillGlossyFrames, kMovingGlossyFrames, min(length(motion) / kMovingShadowSpeed, 1.0f));
	return most * smoothstep(0.0f, kSteadiedLobe, lobe);
}

// How many tiles' rays the reads about a place are, given it and the frame's size in tiles.
float GlossyTilesTold(vec2 place, vec2 tiles)
{
	vec2 inward = min(place, tiles - place);
	vec2 share = min(kGlossyEdgeTiles + kGlossyTilesInward * max(inward, 0.0f), vec2(1.0f));
	return kGlossyTilesAbout * share.x * share.y;
}

// The most frames a history is worth, by how far the rays about are from it on the mean, how much one of them differs
// by chance, and how many there are: what is further off than chance has it is taken for an error of the history's, and
// the history for worth the fewer frames the greater that is. The rays are counted as if each were alone, which those
// of neighbours that share a sequence and a history's texels are not quite: the deviations are a tuned measure and no
// level of confidence. No rays say nothing against it.
float GlossyWorth(float off, float spread, float rays)
{
	float chance = max(spread * spread / max(rays, 1e-6f), 1e-18f);
	float beyond = off * off / chance - kGlossyChanceDeviations * kGlossyChanceDeviations;
	return beyond > 0.0f ? min(kGlossyOffFrames / beyond, kStillGlossyFrames) : kStillGlossyFrames;
}

// How wide a lobe is on the screen about its middle, in pixels, given how far what it mirrors is.
float LobePixels(float lobe, float reach, float pixelAngle)
{
	return lobe * lobe * reach * kGlossyBlurBreadth / pixelAngle;
}

// How noisy a history of so many frames is taken to be, a share: by how much one ray of its tile differs from another,
// against the light it has. It is what the blur is tuned by, and no estimate of the error left. A texel with no history
// is of the frame's one.
float GlossyNoise(float light, float spread, float rays)
{
	return clamp(spread / (max(light, 1e-6f) * sqrt(max(rays, 1.0f)) * kNoisyGlossy), 0.0f, 1.0f);
}

// How wide the blur is, in pixels: as the lobe, or as kNoisyGlossyBlur where it is all noise and the lobe narrower, for
// what is met by few of its rays is farther than the most of them reach; and less the less noise there is.
float GlossyBlurRadius(float breadth, float noise)
{
	return max(breadth, noise * kNoisyGlossyBlur) * mix(kSettledGlossyBlur, 1.0f, noise);
}

// How much a tap so far off counts, of a blur of a deviation: a Gaussian, whose product across and down is round.
float GlossyBlurWeight(float off, float deviation)
{
	return exp(-0.5f * off * off / (deviation * deviation));
}

// The weight a surface multiplies its reflection by, kept as its root, so ten bits do for a dark one's.
vec3 PackWeight(vec3 weight)
{
	return sqrt(clamp(weight, vec3(0.0f), vec3(1.0f)));
}

vec3 UnpackWeight(vec3 packed)
{
	return packed * packed;
}

#endif
