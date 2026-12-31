#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require
#ifdef RAY_QUERY
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
#extension GL_EXT_ray_query : require
#define REFLECTIONS
#define MIRRORS_SCATTERED
#endif

#include "alpha_test.glsl"
#include "draw.glsl"
#include "fade_in.glsl"
#include "frame.glsl"
#include "hazed.glsl"
#include "material.glsl"
#ifdef RAY_QUERY
#include "normal_map.glsl"
#include "vertex_streams.glsl"
#include "rays.glsl"
#endif
#define PLAIN_FRESNEL
#include "water.glsl"
#include "lighting.glsl"
#include "post.glsl"
#ifdef LENS_LAYER
#include "lens_layer.glsl"
#endif

// Water seen from above (docs/rendering.md, "Water"). Its surface reflects as any dielectric does, through the one
// lighting include, with the waves (water.glsl) for its normal. What it does not reflect it lets through: the opaque
// surfaces, read from their copy where the view, bent into the water, meets the bed, less what the water between takes, by
// colour, and with the light the water itself sends back. Its vertex stage is mesh.vert, built as water.vert.

//
// Everyday its rays are traced at half the size (docs/rendering.md, "Water"): built with TRACED_ALONE this traces them, and with
// TRACED_LAID draws the surface with what they met.

// The parameters' places in water.program.yaml.
const uint kWaves = 0u;
const uint kSurface = 1u;
const uint kVolume = 2u;
const uint kDeep = 3u;
const uint kShore = 4u;
const uint kReflectionRoughness = 5u;
const uint kSwell = 6u;

// Whether it has a swell, its program's one variant (Geometry::ProgramVariant).
layout(constant_id = 0) const uint kVariants = 0u;

// The least the longest wave may be, in metres.
const float kLeastWave = 0.01;

// How far off what has no surface behind it is taken to be, in metres.
const float kNoBed = 1.0e5;

// The least of itself the bent view goes down, so that its way to the bed has an end.
const float kLeastDown = 0.05;

// How many times over the bent view's place on the bed is looked for. The first, by the depth straight behind, is well
// past it where the bed rises towards the eye; the rest go by how far the last two missed.
const int kBedReads = 4;

// How much a depth may differ from the last, in metres, and tell nothing of how the miss goes by it; and the least that
// goes by, a metre for a metre being what a level bed's does.
const float kSameDepth = 0.001;
const float kLeastMissed = 0.5;

// How near the bed is near enough, in metres.
const float kFoundBed = 0.01;

// How far beside the bed that something standing before the water hides, in metres, the bed is read in its place: to one
// side and the other, and as many times further again. A post is no wider, and a wall is, where the view is kept straight.
const float kBeside = 0.25;
const float kFurtherBeside = 3.0;
const int kBesideReads = 4;

// Less than this across, of a unit, the view goes straight down, and has no sides.
const float kLeastAcross = 0.001;

// How far under a surface the bent view goes by, in metres, for that to be taken for one seen over a crest; and the least
// square of itself that view is taken to go across.
const float kLeastUnder = 0.5;
const float kLeastBent = 0.05;

// How deep water is taken to be at most where that is, in metres: no bed is seen through more.
const float kMostDeep = 12.0;

// How far from the bed the bent view may be left under a swell, in metres, before the bed is looked for more closely; how
// many times over it is then, and the least share of what is left that each leaves out.
const float kStrayed = 0.3;
const int kSwellReads = 6;
const float kLeastLeftOut = 0.1;

// How much nearer to the eye than the water a place in it may be, as a share of its depth: seen from straight above, a
// wave bends the view a little either way.
const float kNearerShare = 0.01;

// The least a wave's mirrored view goes up, of a unit: one that went down would show the bed as if it were the sky.
const float kLeastUp = 0.02;

// How many of the breaths of wind that ruffle the water go across a gust: a whole number, or they would jump as the wind's
// field comes round. And how weak one is where the water is as calm as it gets, the strongest being as far from the whole.
const float kBreathsAcross = 3.0;
const float kStillBreath = 0.2;

// How much of the way from one pixel shaded to the next a pixel of the frame is, and how many of those are on a side of the square whose rays share
// out the finer waves' slopes, which what they meet is averaged over.
#ifdef TRACED_ALONE
const float kOfPixels = 0.5;
const int kScatterSide = 4;
#else
const float kOfPixels = 1.0;
const int kScatterSide = 2;
#endif

layout(set = 0, binding = 18) uniform sampler2D opaqueCopy;
layout(set = 0, binding = 22) uniform sampler2D sceneDepth;
layout(set = 0, binding = 53) uniform sampler2DArray waterTiles;
#ifdef TRACED_LAID
layout(set = 0, binding = 51) uniform sampler2D laidMirrors;
layout(set = 0, binding = 52) uniform sampler2D laidShade;

// The least share traced of those a pixel reads that there is any of.
const float kLeastLaid = 0.001;
#endif

layout(location = 2) in vec3 fragNormal;
layout(location = 3) in vec3 fragRenderPosition;
layout(location = 4) in vec3 fragWaterPlace;
layout(location = 5) in vec3 fragSwell;
layout(location = 16) flat in vec4 fragSwellRounds[4];
layout(location = 14) flat in vec2 fragFade;
#ifdef RAY_QUERY
layout(location = 1) in vec2 fragRayLeave;
#endif

#ifndef LENS_LAYER
layout(location = 0) out vec4 outColor;
#endif
#ifdef TRACED_ALONE
// How much of the sun reaches it, by colour, and that it was traced at all.
layout(location = 1) out vec4 outShade;
#endif

// The opaque surface seen at a place on the screen, in render space.
vec3 PlaceBehind(vec2 at)
{
	float depth = textureLod(sceneDepth, at, 0.0).r;
	vec3 way = ViewDirection(at);
	float away = depth > 0.0 ? ViewDepthOfReversed(depth, frame.clusterDepth.x) : kNoBed;
	return way * (away / ViewDepth(way));
}

// Where on the screen a place in render space is, or the nearest on the frame's edge: turned over there, the picture would
// have bed from far off, and so of another depth.
vec2 SeenAt(vec3 place)
{
	vec4 clip = frame.projection * frame.view * vec4(place, 1.0);
	return clamp(clip.xy / clip.w * 0.5 + 0.5, vec2(0.0), vec2(1.0));
}

// How deep under the surface an opaque place is that is seen through this point of it, and nothing or less where it stands
// before the water: over it, or in it but nearer to the eye.
float DeepAt(vec3 place, vec3 up, vec3 toViewer)
{
	vec3 above = fragRenderPosition - place;
	float deep = dot(above, up);
	vec3 level = toViewer - up * dot(toViewer, up);
	return dot(above, level) > -kNearerShare * deep ? deep : 0.0;
}

// xy: how steep the waves make the surface along x and z at a place on it, the mean over so many pixels, z: the mean square
// slope of the waves that loses. By the material's waves.
vec3 WavesBy(float pixels, vec4 waves)
{
	vec2 place = fragWaterPlace.xz;
	vec2 across = pixels * kOfPixels * dFdx(place);
	vec2 down = pixels * kOfPixels * dFdy(place);
	vec3 sum = vec3(0.0);
	for (uint tile = 0u; tile < kWaterTiles; ++tile)
	{
		vec2 tileWay = WaterTileWay(tile, radians(waves.z));
		float size = kWaterTileSizes[tile] * max(waves.x, kLeastWave);
		vec3 read = textureGrad(
		    waterTiles, vec3(WaterIntoTile(tileWay, place) / size, waves.w * float(kWaterTiles) + float(tile)),
		    WaterIntoTile(tileWay, across) / size, WaterIntoTile(tileWay, down) / size).xyz;
		sum += vec3(WaterOutOfTile(tileWay, read.xy), max(read.z - dot(read.xy, read.xy), 0.0));
	}
	return sum * vec3(waves.yy, waves.y * waves.y);
}

// The same of the swell under them, which the vertices have the slope of where they are near enough to draw all of it.
vec3 SwellBy(float pixels)
{
	vec4 swell = MaterialParameter(kSwell);
	float longest = SwellLongest(swell);
	float cell = fragSwell.z / longest;
	vec3 sum = vec3(0.0);
	if (cell > kSwellWhole)
	{
		vec2 way = SwellWay(swell);
		vec2 along = WaterIntoTile(way, fragWaterPlace.xz) / longest;
		vec2 across = pixels * kOfPixels * dFdx(along);
		vec2 down = pixels * kOfPixels * dFdy(along);
		for (uint four = 0u; four < kSwellFours; ++four)
			sum += SwellLeft(four, fragSwellRounds[four], along, across, down, cell);
		sum = vec3(-WaterOutOfTile(way, sum.xy), sum.z);
	}
	float steep = swell.x / longest;
	return vec3(fragSwell.xy, 0.0) + sum * vec3(steep, steep, steep * steep);
}

// The normal of the surface where it is so steep, which mirrors no less than the least way up.
vec3 Mirrors(vec3 up, vec3 toViewer, vec2 slope)
{
	vec3 normal = normalize(up - vec3(slope.x, 0.0, slope.y));
	vec3 mirrored = reflect(-toViewer, normal);
	float rises = dot(mirrored, up);
	return rises < kLeastUp ? normalize(normalize(mirrored + up * (kLeastUp - rises)) + toViewer) : normal;
}

// How deep the view bent into the water is where it goes by under an opaque place, in metres.
float DeepUnder(vec3 place, vec3 up, vec3 bent)
{
	vec3 to = place - fragRenderPosition;
	float falls = dot(bent, up);
	vec3 across = bent - up * falls;
	return clamp(-falls * dot(to, across) / max(dot(across, across), kLeastBent), 0.0, kMostDeep);
}

void main()
{
#ifdef TRACED_ALONE
	// Not where all four of its pixels are of something before it.
	vec4 before = textureGather(sceneDepth, kPixelAt.xy / frame.clusterTile.zw);
	if (min(min(before.x, before.y), min(before.z, before.w)) > gl_FragCoord.z)
		discard;
#endif
	vec3 up = normalize(fragNormal);
	vec3 toViewer = normalize(-fragRenderPosition);
	vec4 waves = MaterialParameter(kWaves);
	// Rougher where a breath of wind is and calmer between, as cat's paws are: rough alike all over, its crests made an even
	// pattern.
	float breath = GustAt(kBreathsAcross * fragRenderPosition.xz, kBreathsAcross * frame.wind.moment);
	float breeze = MaterialParameter(kSurface).y;
	waves.y *= mix(1.0 - breeze, 1.0 + breeze, smoothstep(kStillBreath, 1.0 - kStillBreath, breath));
	vec3 drawn = WavesBy(kWaterDrawnBy, waves);
	vec3 swell = kVariants != 0u ? SwellBy(kWaterDrawnBy) : vec3(0.0);
	if (kVariants != 0u)
		drawn += swell;
	vec3 normal = Mirrors(up, toViewer, drawn.xy);

	float roughness = clamp(MaterialParameter(kSurface).x, 0.0, 1.0);
	float alpha = roughness * roughness;
	Surface surface = Surface(vec3(0.0), 0.0, sqrt(sqrt(min(alpha * alpha + drawn.z, 1.0))));
	Lobes lobes = NoLobes();
	lobes.dielectricF0 = vec3(kWaterF0);
#ifdef RAY_QUERY
	LeaveSurface(fragRenderPosition, fragNormal, fragRayLeave);
	// By one of the slopes that the finer waves have there, another at each pixel and in each frame, so they blur it.
	vec3 broad = WavesBy(kWaterMirrorsBy, waves);
	if (kVariants != 0u)
		broad += swell;
	float facing = dot(toViewer, normalize(up - vec3(broad.x, 0.0, broad.y)));
	ivec2 at = ivec2(gl_FragCoord.xy);
#ifdef TRACED_ALONE
	// Every square has the same slopes, so that the mean over them has as much of each wherever it stands.
	at %= kScatterSide;
#endif
	vec2 finer = WaterLean(facing, broad.z) * toViewer.xz +
	             WaterScatter(at.x, at.y, kScatterSide, int(frame.glossy.x), broad.z);
	mirrorsBy = Mirrors(up, toViewer, broad.xy + finer);
	Mirror(MaterialParameter(kReflectionRoughness).x, 1.0, mirrorsBy, mirrorsBy);
#endif
	vec2 scaleBias = WaterScaleBias(clamp(dot(normal, toViewer), 0.0001, 1.0));
	float reflects = kWaterF0 * scaleBias.x + scaleBias.y;
#ifdef TRACED_ALONE
	vec3 lamps = ShadeSurfaceSunlit(surface, lobes, normal, fragRenderPosition, vec3(1.0), 1.0);
	vec3 mirrored = vec3(0.0);
	float access = 1.0;
	MirrorScene(
	    reflect(-toViewer, normal), normal, surface.roughness, mirrorTurn, fragRenderPosition, mirrored, access);
	outColor = vec4(Exposed(laidMirror.rgb + lamps / reflects), laidMirror.a);
	outShade = vec4(laidSun, 1.0);
#else

	// Where the bent view meets the bed: first by how deep it is where the straight one does, then by how deep it was where
	// that led. What stands before the water there is not in it: the bed beside is read for what it hides, or at last what
	// is straight behind.
	vec2 here = gl_FragCoord.xy / frame.clusterTile.zw;
	vec3 behind = PlaceBehind(here);
	float shallow = max(dot(fragRenderPosition - behind, up), 0.0);
	vec3 bent = refract(-toViewer, normal, 1.0 / kWaterIor);
	float down = max(-dot(bent, up), kLeastDown);
	float deep = shallow;
	vec3 bedAt = fragRenderPosition;
	vec3 bed = fragRenderPosition;
	vec2 there = here;
	float missed = 0.0;
	float changed = 0.0;
	float bySlope = 1.0;
	for (int index = 0; index < kBedReads; ++index)
	{
		bedAt = fragRenderPosition + bent * (deep / down);
		there = SeenAt(bedAt);
		bed = PlaceBehind(there);
		float found = dot(fragRenderPosition - bed, up);
		if (found <= 0.0)
			break;
		float misses = deep - found;
		if (abs(misses) < kFoundBed)
			break;
		if (abs(changed) > kSameDepth)
			bySlope = max((misses - missed) / changed, kLeastMissed);
		missed = misses;
		changed = max(-misses / bySlope, -deep);
		deep += changed;
	}
	deep = DeepAt(bed, up, toViewer);
	if (kVariants != 0u)
	{
		// Over a crest what is straight behind may be higher than the water, and far.
		float goes = DeepUnder(behind, up, bent);
		float under = max(goes + dot(behind - fragRenderPosition, up), 0.0);
		under *= smoothstep(kLeastUnder, 2.0 * kLeastUnder, under);
		float past = max(shallow, goes);
		shallow += under;
		float closest = distance(bed, bedAt);
		if (deep <= 0.0 || closest > kStrayed)
		{
			// The bent view meets the bed between where it is still before what is seen there and where it is past that: at
			// the water, and by where it goes by under what is straight behind. The closest to it is taken for it.
			deep = shallow;
			there = here;
			closest = kNoBed;
			float before = 0.0;
			float nearer = distance(behind, fragRenderPosition);
			float further = past;
			float side = 0.0;
			for (int index = 0; index < kSwellReads && closest > kFoundBed; ++index)
			{
				float share = clamp(nearer / (nearer + further), kLeastLeftOut, 1.0 - kLeastLeftOut);
				float tried = mix(before, past, share);
				bedAt = fragRenderPosition + bent * (tried / down);
				vec2 at = SeenAt(bedAt);
				bed = PlaceBehind(at);
				float gap = length(bed) - length(bedAt);
				float bedDeep = DeepAt(bed, up, toViewer);
				if (abs(gap) < closest && (gap > 0.0 || bedDeep > 0.0))
				{
					closest = abs(gap);
					there = at;
					deep = gap > 0.0 ? max(tried, bedDeep) : bedDeep;
				}
				if (gap > 0.0)
				{
					before = tried;
					nearer = gap;
					further *= side > 0.0 ? 0.5 : 1.0;
				}
				else
				{
					past = tried;
					further = -gap;
					nearer *= side < 0.0 ? 0.5 : 1.0;
				}
				side = gap;
			}
		}
	}
	else
	{
		vec3 side = cross(up, toViewer);
		side *= kBeside / max(length(side), kLeastAcross);
		for (int index = 0; index < kBesideReads && deep <= 0.0; ++index)
		{
			there = SeenAt(bedAt + side);
			deep = DeepAt(PlaceBehind(there), up, toViewer);
			side *= index == 1 ? -kFurtherBeside : -1.0;
		}
		if (deep <= 0.0)
		{
			deep = shallow;
			there = here;
		}
	}

	// The light from the bed has come down through the water too, and the water's own only from as far as it is seen into.
	vec4 volume = MaterialParameter(kVolume);
	vec3 crossed = VolumeAttenuation(volume.rgb, volume.a, deep / down);
#ifdef TRACED_LAID
	// The mean of them round it (laid_tent.frag).
	vec2 laidAt = 0.5 * gl_FragCoord.xy / vec2(textureSize(laidMirrors, 0));
	laidMirror = textureLod(laidMirrors, laidAt, 0.0);
	vec4 shade = textureLod(laidShade, laidAt, 0.0);
	// Of those traced: beside what stands before the water some are not.
	shade.a = max(shade.a, kLeastLaid);
	laidMirror /= shade.a;
	laidMirror.rgb /= exposure.scale;
	laidSun = shade.rgb / shade.a;
#endif
	surface.baseColor = MaterialParameter(kDeep).rgb * (1.0 - crossed);
	vec3 light =
	    ShadeSurfaceSunlit(surface, lobes, normal, fragRenderPosition, vec3(1.0), 1.0);
	vec3 through = crossed * VolumeAttenuation(volume.rgb, volume.a, deep) *
	               (1.0 - reflects);
	float comesIn = smoothstep(0.0, max(MaterialParameter(kShore).x, 0.001), shallow);
#ifdef LENS_LAYER
	LayLens(gl_FragCoord.z, light * comesIn, comesIn * (1.0 - max(max(through.r, through.g), through.b)));
#else
	vec3 seen = textureLod(opaqueCopy, there, 0.0).rgb;
	vec3 beside = textureLod(opaqueCopy, here, 0.0).rgb;
	Veil veil = Veil(vec3(0.0), vec3(1.0));
	if (kHazed)
	{
		// What lies before the water is taken off what is behind it, to be laid over all it shows.
		veil = VeilTo(fragRenderPosition);
		vec3 before = Exposed(veil.light);
		vec3 clears = max(veil.through, vec3(kLeastVeilThrough));
		seen = max(seen - before, vec3(0.0)) / clears;
		beside = max(beside - before, vec3(0.0)) / clears;
	}
	vec3 colour = mix(beside, light + seen * through, comesIn);
	if (kHazed)
		colour = Hazed(veil, colour, vec3(0.0));
	outColor = vec4(colour, 1.0 + LaidOver(colour));
#endif
#endif
	if (FadedOut(fragFade))
		discard;
}
