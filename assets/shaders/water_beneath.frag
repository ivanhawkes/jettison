#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require
#ifdef RAY_QUERY
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
#extension GL_EXT_ray_query : require
#define REFLECTIONS
#define MATT_HITS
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
#include "water.glsl"
#include "lighting.glsl"
#include "post.glsl"
#include "water_surface.glsl"

// Water's surface seen from beneath, by a camera in it (docs/rendering.md, "Under water"). The world over it is bent into a
// round window overhead, and past that window's edge the surface mirrors all of what is below. One ray a pixel says what the
// one of the two that shows the most meets.
//
// As from above (water.frag), everyday the rays are traced at half the size: built with TRACES_HALF this traces them, and with
// READS_HALF draws the surface with what they met.

// How far from upright a face of the mesh may be, by its cosine, and be the water's surface: a tank's sides are not.
const float kUpright = 0.5;

// The least the mirrored view goes down, of a unit, whatever the wave.
const float kLeastDown = 0.02;

// How far to its own side of the water's level a way from the surface starts at least, in metres: at the level itself rounding
// would say whether it is in the water.
const float kOffLevel = 0.001;

// How much brighter the world is in the window than outside: all of a half ball of it is seen in so much less of one.
const float kWindowBrighter = kWaterIor * kWaterIor;

// How far a wave's slope turns the view out of the water, by that slope, overhead.
const float kBentBy = kWaterIor - 1.0;

// How far off what has nothing behind it is taken to be, in metres; and by how much of the frame, at its edges, what is seen
// there gives way to the environment's cube.
const float kNothing = 1.0e5;
const float kFrameEdge = 0.1;

// The least share of any colour that water has to let through for what is behind it to be worked out without the water: of
// less there is only rounding, which came out as red dots.
const float kLeastLeft = 0.05;

layout(set = 0, binding = 22) uniform sampler2D sceneDepth;
#ifndef TRACES_HALF
layout(set = 0, binding = 18) uniform sampler2D opaqueCopy;
#endif
#ifdef READS_HALF
layout(set = 0, binding = 51) uniform sampler2D laidLight;
layout(set = 0, binding = 52) uniform sampler2D laidOpen;

// The least share, of the rays a pixel reads, of those that went its own way, out or back down, for it to go by them.
const float kLeastLaid = 0.05;
#endif

layout(location = 14) flat in vec2 fragFade;

layout(location = 0) out vec4 outColor;
#ifdef TRACES_HALF
// x: whether that way meets nothing, y: whether it is the mirrored one, and w: that it was traced at all.
layout(location = 1) out vec4 outOpen;
#endif

// What a way from the surface comes to: its light in nits, through all that lies between, and how much of it meets nothing.
struct Met
{
	vec3 light;
	float open;
};

// The sky, by a way that leaves the water, and by one that goes down the water with no end. What is traced at half the size
// leaves it to the pixels that read it, each by its own way.
Met MeetsNothing(vec3 from, vec3 way, bool leaves)
{
#ifdef TRACES_HALF
	return Met(vec3(0.0), 1.0);
#else
	float distance = kHazeFarthest;
	return Met(
	    leaves ? Veiled(VeilOfSky(from, way), PrefilteredRadiance(way, 0.0))
	           : VeilOfWater(from, way, distance).light,
	    1.0);
#endif
}

#ifdef READS_HALF
// What the rays about the pixel met that went the way it goes, by how near each is: another's would leave a rim of what is
// behind the window's edge along it. The light of what meets nothing is the pixel's own.
Met Laid(vec3 from, vec3 way, bool mirrors)
{
	vec2 at = 0.5 * gl_FragCoord.xy - 0.5;
	ivec2 first = ivec2(floor(at));
	vec2 nearer = at - vec2(first);
	vec3 light = vec3(0.0);
	float open = 0.0;
	float sum = 0.0;
	for (int index = 0; index < 4; ++index)
	{
		ivec2 aside = ivec2(index & 1, index >> 1);
		ivec2 there = clamp(first + aside, ivec2(0), textureSize(laidOpen, 0) - 1);
		vec4 told = texelFetch(laidOpen, there, 0);
		vec2 share = mix(1.0 - nearer, nearer, vec2(aside));
		float counts = told.w > 0.0 && (told.y > 0.5) == mirrors ? share.x * share.y : 0.0;
		light += counts * texelFetch(laidLight, there, 0).rgb;
		open += counts * told.x;
		sum += counts;
	}
	if (sum < kLeastLaid)
		return MeetsNothing(from, way, !mirrors);
	open /= sum;
	light /= sum * exposure.scale;
	if (open > 0.0)
		light += open * MeetsNothing(from, way, !mirrors).light;
	return Met(light, open);
}
#else
#ifndef TRACES_HALF
// Out of the water with no rays: what the frame has behind the surface, that far off along the bent view, with no water before
// it; and the environment's cube past the frame's edges.
Met MeetsOnScreen(vec3 from, vec3 way)
{
	Met nothing = MeetsNothing(from, way, true);
	vec2 here = gl_FragCoord.xy / frame.clusterTile.zw;
	float depth = textureLod(sceneDepth, here, 0.0).r;
	float away = depth > 0.0 ? ViewDepthOfReversed(depth, frame.clusterDepth.x) / ViewDepth(ViewDirection(here))
	                         : kNothing;
	vec3 place = fragRenderPosition + way * max(away - length(fragRenderPosition), 0.0);
	vec4 clip = frame.projection * frame.view * vec4(place, 1.0);
	if (clip.w <= 0.0)
		return nothing;
	vec2 there = clip.xy / clip.w * 0.5 + 0.5;
	vec2 inside = smoothstep(vec2(0.0), vec2(kFrameEdge), min(there, 1.0 - there));
	float share = inside.x * inside.y;
	float behind = textureLod(sceneDepth, there, 0.0).r;
	if (share <= 0.0 || behind <= 0.0)
		return nothing;
	vec3 seen = textureLod(opaqueCopy, there, 0.0).rgb / exposure.scale;
	vec3 straight = ViewDirection(there);
	float distance = ViewDepthOfReversed(behind, frame.clusterDepth.x) / ViewDepth(straight);
	if (ThroughSurface(frame.underwater, straight, distance))
		seen = Veiled(VeilAlong(from, way, length(straight * distance - from), kNoBody), seen);
	else
	{
		vec3 start = vec3(0.0);
		Veil water = VeilOfWater(start, straight, distance);
		seen = max(seen - water.light, vec3(0.0)) / max(water.through, vec3(kLeastVeilThrough));
		float left = min(min(water.through.r, water.through.g), water.through.b);
		share *= smoothstep(kLeastLeft, 2.0 * kLeastLeft, left);
	}
	return Met(mix(nothing.light, seen, share), 1.0 - share);
}
#endif

Met Meets(vec3 from, vec3 way, bool leaves)
{
#ifdef RAY_QUERY
	if (kMirrors && frame.effects.w != 0u)
	{
		vec3 origin = fragRenderPosition;
		vec3 along = way;
		RayHit hit;
		if (!TraceReflection(origin, origin, along, hit) || BodyBefore(origin, along, hit.distance))
			return MeetsNothing(from, way, leaves);
		float breadth = frame.environment.y * (length(fragRenderPosition) + hit.distance);
		return Met(
		    Veiled(
		        VeilAlong(from, way, hit.distance, kNoBody), HitRadiance(origin, along, hit, breadth)),
		    0.0);
	}
#endif
#ifndef TRACES_HALF
	if (leaves)
		return MeetsOnScreen(from, way);
#endif
	return MeetsNothing(from, way, false);
}
#endif

// The sun as it is seen along a way out of the water, blurred by the waves too fine to draw, by their mean square slope.
vec3 SunSeen(vec3 way, float rough)
{
	if (frame.sunDirection.w == 0.0)
		return vec3(0.0);
	float broad = frame.sunDisc.y * frame.sunDisc.y + kBentBy * kBentBy * rough;
	vec3 off = way - frame.sunDirection.xyz;
	return frame.sunColorLux.rgb *
	       (frame.sunDirection.w * frame.sunColorLux.a / (kPi * broad) * exp(-dot(off, off) / broad));
}

void main()
{
#ifdef TRACES_HALF
	// Not where all four of its pixels are of something before it.
	vec4 before = textureGather(sceneDepth, 2.0 * gl_FragCoord.xy / frame.clusterTile.zw);
	if (min(min(before.x, before.y), min(before.z, before.w)) > gl_FragCoord.z)
		discard;
#endif
	vec3 up = normalize(fragNormal);
	if (dot(up, frame.underwater.depth.xyz) < kUpright)
		discard;
	vec3 drawn = WavesBy(kWaterDrawnBy, WavesHere());
	if (kVariants != 0u)
		drawn += SwellBy(kWaterDrawnBy);
	vec3 goes = normalize(fragRenderPosition);
	vec3 normal = normalize(vec3(drawn.x, 0.0, drawn.y) - up);
	vec3 bent = refract(goes, normal, kWaterIor);
	vec3 mirrored = reflect(goes, normal);
	mirrored = normalize(mirrored - up * max(dot(mirrored, up) + kLeastDown, 0.0));
	float reflects = WaterMirrorsInside(-dot(bent, normal));
	bool mirrors = reflects > 0.5;

	// The water ends at its level for the haze, and the swell stands over that here and under it there.
	float over = dot(frame.underwater.depth.xyz, fragRenderPosition) - frame.underwater.depth.w;
	vec3 inWater = fragRenderPosition - up * max(over + kOffLevel, 0.0);
	vec3 inAir = fragRenderPosition - up * min(over - kOffLevel, 0.0);
#ifdef READS_HALF
	Met met = Laid(mirrors ? inWater : inAir, mirrors ? mirrored : bent, mirrors);
#else
	Met met = mirrors ? Meets(inWater, mirrored, false) : Meets(inAir, bent, true);
#endif
#ifdef TRACES_HALF
	outColor = vec4(Exposed(met.light), 1.0);
	outOpen = vec4(met.open, mirrors ? 1.0 : 0.0, 0.0, 1.0);
#else
	Met below = met;
	Met above = met;
	if (mirrors)
		above = reflects < 1.0 ? MeetsNothing(inAir, bent, true) : Met(vec3(0.0), 0.0);
	else
		below = MeetsNothing(inWater, mirrored, false);
	above.light += SunSeen(bent, drawn.z) * above.open;
	vec3 light = mix(above.light * kWindowBrighter, below.light, reflects);
	vec3 colour = Hazed(VeilTo(fragRenderPosition), Exposed(light), vec3(0.0));
	outColor = vec4(colour, 1.0 + LaidOver(colour));
#endif
	if (FadedOut(fragFade))
		discard;
}
