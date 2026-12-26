#version 450
#extension GL_GOOGLE_include_directive : require

#include "frame.glsl"
#include "motion.glsl"
#include "soft_shadows.glsl"
#include "glossy.glsl"
#include "glossy_history.glsl"

// Glossy reflections' first pass (docs/rendering.md, "Glossy reflections"): for each tile of the frame's rays, how much
// of the history there is still what they show (x, a share), and how much one ray differs from it by chance (y), which
// is kept from frame to frame: a tile whose few rays all miss a small lamp has not lost it; and the light it has on the
// mean (z), which the noise is told against.

// What the last frame left here.
layout(set = 1, binding = 5) uniform sampler2D lastTiles;

// post.parameters, x: the exposure, y: 1 where the last frame left a history.
#include "post_pass.glsl"

layout(location = 0) out vec4 outTile;

void main()
{
	outTile = vec4(1.0, 0.0, 0.0, 0.0);
	if (post.parameters.y == 0.0)
		return;
	ivec2 tile = ivec2(gl_FragCoord.xy);
	ivec2 size = ivec2(frame.clusterTile.zw);

	// Those traced in this frame, of every other pixel at most.
	const int kRays = kGlossyTile * kGlossyTile / 2;
	int turn = int(frame.glossy.x);
	int side = int(frame.glossy.z);
	ivec2 within = TurnOfRay(turn, side);
	int across = kGlossyTile / side;
	int skipped = side == 1 ? 2 : 1;
	uvec2 marks[kRays];
	ivec2 pixels[kRays];
	uint lights[kRays];
	int count = 0;
	float reach = 0.0;
	for (int index = 0; index < across * across; index += skipped)
	{
		int y = index / across;
		int x = index % across + (skipped == 2 ? (y + turn) & 1 : 0);
		ivec2 texel = tile * across + ivec2(x, y);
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
		float history = GlossyLuma(last.light);
		float difference = GlossyLuma(RayLight(lights[index], post.parameters.x)) - history;

		// A young history is itself of few rays.
		off += difference;
		squares += difference * difference / (1.0 + 1.0 / last.age);
		brightness += history;
		motion += last.motion;
		held += 1.0;
	}
	if (held == 0.0)
		return;
	float mean = off / held;
	float seen = sqrt(squares / held);

	// About their own mean: a change all the rays show is no chance, however few they are.
	float chance = sqrt(max(squares / held - mean * mean, 0.0));
	ivec2 lastTile = clamp(
	    tile - ivec2(round(motion / held / float(kGlossyTile))), ivec2(0), textureSize(lastTiles, 0) - 1);
	float before = texelFetch(lastTiles, lastTile, 0).y;
	outTile.x = GlossyKept(
	    mean, max(max(chance, before), kLeastGlossySpread * brightness / held), held);
	outTile.z = brightness / held;
	outTile.y = before > 0.0 && outTile.x > 0.0
	                ? sqrt(mix(before * before, seen * seen, kGlossySpreadKept))
	                : seen;
}
