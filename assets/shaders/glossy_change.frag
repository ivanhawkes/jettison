#version 450
#extension GL_GOOGLE_include_directive : require

#include "frame.glsl"
#include "motion.glsl"
#include "soft_shadows.glsl"
#include "glossy.glsl"
#include "glossy_history.glsl"

// Glossy reflections' second pass (docs/rendering.md, "Glossy reflections"): for each tile of the frame's rays, summed
// over them, so that several tiles' add up: how far they are from the history (x); how much one differs from it by
// chance, squared (y), which is kept from frame to frame; the light the history has (z), which the noise is told
// against; and how many rays there are (w). The light is in the display's whites, of which a ray has so many at most
// (kMostGlossyLight): a half float holds a tile's sum of their squares whatever the exposure.

// What the last frame left here.
layout(set = 1, binding = 5) uniform sampler2D lastTiles;

// post.parameters, x: the exposure, y: 1 where the last frame left a history, z: the exposure over the last frame's.
#include "post_pass.glsl"

layout(location = 0) out vec4 outTile;

void main()
{
	outTile = vec4(0.0);
	if (post.parameters.y == 0.0)
		return;
	ivec2 tile = ivec2(gl_FragCoord.xy);
	ivec2 size = ivec2(frame.clusterTile.zw);

	// Those traced in this frame, every one: by half of them a thing that moves is told from chance a frame later.
	const int kRays = kGlossyTile * kGlossyTile;
	int side = int(frame.glossy.z);
	ivec2 within = TurnOfRay(int(frame.glossy.x), side);
	int across = kGlossyTile / side;
	uvec2 marks[kRays];
	ivec2 pixels[kRays];
	uint lights[kRays];
	int count = 0;
	float reach = 0.0;
	for (int index = 0; index < across * across; ++index)
	{
		ivec2 texel = tile * across + ivec2(index % across, index / across);
		ivec2 pixel = texel * side + within;
		if (any(greaterThanEqual(pixel, size)))
			continue;
		uvec2 ray = texelFetch(glossyRays, texel, 0).xy;
		if (ray.y == 0u)
			continue;
		marks[count] = texelFetch(glossyPixels, pixel, 0).xy;
		pixels[count] = pixel;
		lights[count] = ray.x;
		reach += 1.0 / uintBitsToFloat(ray.y);
		++count;
	}
	if (count == 0)
		return;
	reach = float(count) / reach;

	float off = 0.0;
	float squares = 0.0;
	float brightness = 0.0;
	vec2 motion = vec2(0.0);
	float held = 0.0;
	for (int index = 0; index < count; ++index)
	{
		GlossyHistory last = LastGlossy(
		    pixels[index], texelFetch(sceneDepth, pixels[index], 0).r, marks[index], reach);
		if (last.age <= 0.0)
			continue;
		float history = GlossyLuma(BoundRay(last.light, post.parameters.x)) * post.parameters.x;
		float difference =
		    GlossyLuma(RayLight(lights[index], post.parameters.x)) * post.parameters.x - history;

		// A young history is itself of few rays.
		off += difference;
		squares += difference * difference / (1.0 + 1.0 / last.age);
		brightness += history;
		motion += last.motion;
		held += 1.0;
	}
	if (held == 0.0)
		return;
	float seen = squares / held;

	// What the tiles about have seen too: a small lamp is missed by all of one tile's rays for some frames at a time, and
	// is not gone.
	ivec2 lastTile = tile - ivec2(round(motion / held / float(kGlossyTile)));
	float before = 0.0;
	float shares = 0.0;
	for (int index = 0; index < 9; ++index)
	{
		ivec2 aside = ivec2(index % 3, index / 3) - 1;
		ivec2 there = clamp(lastTile + aside, ivec2(0), textureSize(lastTiles, 0) - 1);
		vec4 last = texelFetch(lastTiles, there, 0) * float((2 - abs(aside.x)) * (2 - abs(aside.y)));
		before += last.y;
		shares += last.w;
	}
	// What the last frame kept is in its own whites.
	before = shares > 0.0 ? before / shares * post.parameters.z * post.parameters.z : seen;
	outTile = vec4(off, held * mix(before, seen, kGlossySpreadKept), brightness, held);
}
