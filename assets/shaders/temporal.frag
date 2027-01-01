#version 450
#extension GL_GOOGLE_include_directive : require

// The frame out of this frame's one sample a pixel and what the frames before it left (docs/rendering-effects.md,
// "Temporal anti-aliasing"): each pixel's colour then, found by its motion, held to what its neighbours are
// now, and this frame's mixed in by one over its age. The alpha is the age, and how long the pixel still
// holds a thin feature (temporal.glsl's PackHistory). The next frame reads what this one writes.

#include "debug_view.glsl"
#include "frame.glsl"
#include "motion.glsl"
#include "temporal.glsl"

layout(set = 1, binding = 0) uniform sampler2D sceneColour;
layout(set = 1, binding = 1) uniform sampler2D sceneDepth;
layout(set = 1, binding = 2) uniform sampler2D sceneMotion;
// The last frame, filtered.
layout(set = 1, binding = 3) uniform sampler2D history;

layout(std430, set = 0, binding = 26) readonly buffer LastDepths
{
	uint lastDepths[];
};

// post.parameters, x: 1 for each pixel's own sample as it is, with nothing of its neighbours or of the frames
// before.
#include "post_pass.glsl"

layout(location = 0) in vec2 fragUv;
layout(location = 0) out vec4 outColor;

// The motion debug view's colour a pixel of movement: grey is still, and a full channel four pixels.
const float kMotionViewScale = 0.125;

// Farther behind a surface than anything mirrored is.
const float kNoMirror = 1.0e6;

// What is not a number stays out: a history that took one in would never be rid of it.
vec3 Sane(vec3 colour)
{
	return mix(vec3(0.0), min(colour, vec3(kMostRadiance)), greaterThanEqual(colour, vec3(0.0)));
}

// The history about a point in pixels, by the cubic's sixteen texels in nine filtered taps, at this frame's
// exposure, compressed and as luma and chroma.
vec3 HistoryAt(vec2 at, vec2 size, float share)
{
	vec2 middle = floor(at - 0.5) + 0.5;
	vec2 past = at - middle;
	vec4 across = CatmullRom(past.x);
	vec4 down = CatmullRom(past.y);
	float placesX[3] = float[3](middle.x - 1.0, middle.x + across.z / (across.y + across.z), middle.x + 2.0);
	float placesY[3] = float[3](middle.y - 1.0, middle.y + down.z / (down.y + down.z), middle.y + 2.0);
	float weightsX[3] = float[3](across.x, across.y + across.z, across.w);
	float weightsY[3] = float[3](down.x, down.y + down.z, down.w);
	vec3 sum = vec3(0.0);
	for (int y = 0; y < 3; ++y)
		for (int x = 0; x < 3; ++x)
		{
			vec3 tap = textureLod(history, vec2(placesX[x], placesY[y]) / size, 0.0).rgb;
			sum += Compressed(tap * exposure.change, share) * (weightsX[x] * weightsY[y]);
		}
	return LumaChroma(clamp(sum, vec3(0.0), vec3(1.0)));
}

void main()
{
	ivec2 pixel = ivec2(gl_FragCoord.xy);
	vec2 size = frame.clusterTile.zw;
	ivec2 last = ivec2(size) - 1;

	// Read first, for what they are compressed by hangs on the brightest.
	vec4 drawn[9];
	float brightest = 0.0;
	for (int index = 0; index < 9; ++index)
	{
		ivec2 at = clamp(pixel + ivec2(index % 3, index / 3) - 1, ivec2(0), last);
		drawn[index] = texelFetch(sceneColour, at, 0);
		drawn[index].rgb = Sane(drawn[index].rgb);
		brightest = max(brightest, max(max(drawn[index].r, drawn[index].g), drawn[index].b));
	}
	if (post.parameters.x != 0.0)
	{
		outColor = vec4(drawn[4].rgb, PackHistory(1.0, 0.0, false));
		return;
	}
	float share = CompressionShare(brightest);

	// The neighbourhood: its colours' mean and spread, the pixel's own colour filtered from the samples
	// about its middle, and the nearest surface in it, whose movement an edge takes, being its.
	vec3 mean = vec3(0.0);
	vec3 squares = vec3(0.0);
	vec3 least = vec3(1.0e6);
	vec3 most = vec3(-1.0e6);
	vec3 filtered = vec3(0.0);
	float weights = 0.0;
	float lumas[9];
	float depths[9];
	float nearest = -1.0;
	ivec2 nearestPixel = pixel;
	vec2 middle = vec2(pixel) + 0.5;

	// How far behind its surface the nearest mirrored thing is, and whether all that is here is mirrors: an
	// edge of one moves as the surface does.
	float behind = kNoMirror;
	bool mirror = true;

	// Whether all that is here moves together: a thing thinner than a pixel that moves apart from what is behind
	// it would, in a frame that misses it, be held where that went.
	vec2 skyMotion = SkyMotionOf(
	                     middle, size, vec2(frame.projection[0][0], frame.projection[1][1]),
	                     transpose(mat3(frame.view)), lastViewProjection, 0.0)
	                     .xy;
	bool overlaid = false;
	vec2 leastMotion = vec2(1.0e6);
	vec2 mostMotion = vec2(-1.0e6);
	for (int index = 0; index < 9; ++index)
	{
		ivec2 offset = ivec2(index % 3, index / 3) - 1;
		ivec2 at = clamp(pixel + offset, ivec2(0), last);
		vec3 colour = LumaChroma(Compressed(drawn[index].rgb, share));
		mirror = mirror && drawn[index].a < 0.0;
		behind = min(behind, abs(drawn[index].a));
		lumas[index] = colour.x;
		mean += colour;
		squares += colour * colour;
		least = min(least, colour);
		most = max(most, colour);
		vec2 from = vec2(offset) - jitter.xy;
		float weight = exp(-kReconstructionFalloff * dot(from, from));
		filtered += colour * weight;
		weights += weight;
		float depth = texelFetch(sceneDepth, at, 0).r;
		depths[index] = depth;
		vec4 written = texelFetch(sceneMotion, at, 0);
		bool over = IsOverlaid(written);
		vec2 moved = depth > 0.0 || over ? written.xy : skyMotion;
		leastMotion = min(leastMotion, moved);
		mostMotion = max(mostMotion, moved);

		// What is blended over a surface is before it, and the pixel's own before its neighbours'.
		if (over && (!overlaid || index == 4))
			nearestPixel = at;
		else if (!overlaid && depth > nearest)
			nearestPixel = at;
		overlaid = overlaid || over;
		nearest = max(nearest, depth);
	}
	mean /= 9.0;
	vec3 deviation = sqrt(max(squares / 9.0 - mean * mean, vec3(0.0)));
	filtered /= weights;

	vec4 motion = nearest > 0.0 || overlaid
	                  ? texelFetch(sceneMotion, nearestPixel, 0)
	                  : vec4(skyMotion, 1.0, jitter.z);

	// What covered the surface is found where the surface was, and its history where what it shows was.
	ivec2 was = clamp(ivec2(floor(middle - motion.xy)), ivec2(0), last);
	if (mirror && motion.w > 0.0 && !overlaid)
		motion = MirroredMotionOf(
		    vec2(nearestPixel) + 0.5 - jitter.xy, nearest, motion, behind, size,
		    vec2(frame.projection[0][0], frame.projection[1][1]), frame.clusterDepth.x,
		    transpose(mat3(frame.view)), lastViewProjection);
	if (frame.counts.y == kDebugViewMotion)
	{
		outColor = vec4(clamp(0.5 + motion.xy * kMotionViewScale, 0.0, 1.0), 0.0, 0.0);
		return;
	}

	// The history, where the surface was on the screen and was seen there.
	vec2 at = middle - motion.xy;
	ivec2 texel = ivec2(floor(at));
	float frames = jitter.z > 0.0 ? motion.w : 0.0;
	if (any(lessThan(texel, ivec2(0))) || any(greaterThan(texel, last)))
		frames = 0.0;
	else if (
	    !overlaid && WasCovered(
	             LastDepth(max(nearest, 0.0), motion.z),
	             uintBitsToFloat(lastDepths[was.y * int(size.x) + was.x])))
		frames = 0.0;

	// Of light laid over a surface, the movement is not its own, unless it was written.
	bool laid = !overlaid && MostlyLaid(drawn[4].a, drawn[4].rgb);
	// Nor is what is thin on a surface that keeps fewer frames than the phases' turn, a wave's or a screen's drawn anew: its
	// look has changed by the next frame, and held it would stay as a line where the wave's edge was.
	bool fleeting = laid || (motion.w > 0.0 && motion.w < float(kTemporalPhases));
	bool together = all(lessThan(mostMotion - leastMotion, vec2(kTogetherMotion)));
	bool thin = together && !fleeting && IsThin(
	                                      lumas[0], lumas[1], lumas[2], lumas[3], lumas[4], lumas[5], lumas[6],
	                                      lumas[7], lumas[8], most.x - least.x);
	float hold = thin ? 1.0 : 0.0;
	bool painted = thin && IsLevel(depths[0], depths[4], depths[8]) && IsLevel(depths[1], depths[4], depths[7]) &&
	               IsLevel(depths[2], depths[4], depths[6]) && IsLevel(depths[3], depths[4], depths[5]);
	vec3 colour = filtered;
	float age = 0.0;

	// What was lit by a lamp that has just gone out, or was dark, is not what a thin thing is now.
	bool jumped = jitter.w > 0.0;
	if (frames > 0.0)
	{
		bool still = motion.xy == vec2(0.0);
		vec4 before = texelFetch(history, texel, 0);
		vec3 kept = still ? LumaChroma(Compressed(before.rgb * exposure.change, share))
		                  : HistoryAt(at, size, share);
		age = min(min(HistoryAge(before.a), frames), MostFrames(motion.xy));

		// A thing no longer drawn is not one the samples missed.
		float held = jumped ? 0.0 : max(HistoryHold(before.a) - 1.0 / float(kTemporalPhases), 0.0);
		for (int index = 0; index < kMostGone && held > 0.0; ++index)
			if (all(greaterThan(at, gone[index].xy)) && all(lessThan(at, gone[index].zw)))
				held = 0.0;
		// Nor one that light is laid over now, or whose surface changes.
		if (!thin && !fleeting && held > 0.0)
		{
			hold = held;
			painted = HistoryPainted(before.a);
		}

		// Light laid over a surface does not move as it does, and a particle's was not there before.
		if (laid && !still)
			age = min(age, kLaidFrames);
		if (MostlyPassing(drawn[4].a, drawn[4].rgb))
		{
			age = 0.0;
			hold = 0.0;
		}

		// Held to the neighbours, but for a thin thing, which some frames miss; and a painted one to all there is
		// among them, for a texture is no finer than its pixels, and what none of the nine shows has gone.
		if (hold == 0.0 || jumped)
		{
			vec3 low = max(mean - deviation * kHistoryDeviations, least);
			vec3 high = min(mean + deviation * kHistoryDeviations, most);

			// What a rough glass shows is of a copy of the frame so small that a jittered edge changes all of it.
			if (still && overlaid && MostlyLaid(drawn[4].a, drawn[4].rgb))
			{
				low = min(low, mean - mean.x * kRefractedSlack);
				high = max(high, mean + mean.x * kRefractedSlack);
			}
			kept = ClipToBox(kept, 0.5 * (low + high), 0.5 * (high - low));
		}
		else if (painted)
			kept = ClipToBox(kept, 0.5 * (least + most), 0.5 * (most - least));
		colour = mix(kept, filtered, 1.0 / (age + 1.0));
	}
	outColor = vec4(
	    min(Expanded(max(FromLumaChroma(colour), vec3(0.0)), share), vec3(kMostRadiance)),
	    PackHistory(age + 1.0, hold, hold > 0.0 && painted));
}
