#version 450
#extension GL_GOOGLE_include_directive : require

// Motion blur (docs/rendering-effects.md, "Motion blur"), at half the frame's size, in two: each pixel along its own
// sweep, over its own surface and what is seen behind it; and what passes before it, along the longest sweep about,
// each tap counted for as long as its own surface is over the pixel (post.glsl). motion_blur_mix.frag lays them over the
// frame, and fills in between the taps, which four pixels share out (after Guertin, McGuire and Nowrouzezahrai, "A Fast
// and Stable Feature-Aware Motion Blur Filter", 2014, and Jimenez, 2014).
layout(set = 1, binding = 0) uniform sampler2D hdrColor;
layout(set = 1, binding = 1) uniform sampler2D sweeps;
layout(set = 1, binding = 2) uniform sampler2D tiles;

#include "post.glsl"

// post.parameters, x: a tile's side, in half-size pixels.
#include "post_pass.glsl"

// Each premultiplied by its alpha: how much of a pixel of this sweep is its blur (DofBlend), and how much of the time
// something is before it.
layout(location = 0) out vec4 outOwn;
layout(location = 1) out vec4 outPassing;

void main()
{
	outOwn = vec4(0.0);
	outPassing = vec4(0.0);
	ivec2 texel = ivec2(gl_FragCoord.xy);
	vec2 reach = texelFetch(tiles, texel / int(post.parameters.x), 0).xy;
	float furthest = length(reach);
	if (furthest <= kDofSharpRadius)
		return;

	vec2 size = vec2(textureSize(sweeps, 0));
	vec2 whole = vec2(textureSize(hdrColor, 0));
	vec3 here = texelFetch(sweeps, texel, 0).xyz;
	float swept = length(here.xy);
	float blurred = DofBlend(swept);
	int turn = SweepTurn(texel.x, texel.y);
	vec4 own = vec4(0.0);
	vec4 passing = vec4(0.0);
	for (int index = 0; index < 2 * kSweepTaps; ++index)
	{
		bool ofOwn = index < kSweepTaps;
		if (ofOwn && blurred <= 0.0)
			continue;
		float along = SweepAlong(index % kSweepTaps, turn, ofOwn ? swept : furthest);
		vec2 at = floor(gl_FragCoord.xy + 0.5 * along * (ofOwn ? here.xy : reach));
		if (any(lessThan(at, vec2(0.0))) || any(greaterThanEqual(at, size)))
			continue;
		vec3 tap = texelFetch(sweeps, ivec2(at), 0).xyz;
		float before = SweepBefore(tap, here);
		float counts = 1.0 - before;
		if (!ofOwn)
			counts = before *
			         SweepCover(abs(dot(tap.xy, reach)) / furthest, abs(along) * furthest, furthest);
		if (counts <= 0.0)
			continue;

		// The mean of the four pixels it stands for, so that none is of a surface it does not know of.
		vec4 light = vec4(textureLod(hdrColor, (2.0 * at + 1.0) / whole, 0.0).rgb, 1.0) * counts;
		if (ofOwn)
			own += light;
		else
			passing += light;
	}
	if (own.a > 0.0)
		outOwn = own / own.a * blurred;
	outPassing = passing / max(passing.a, 1.0);
}
