#version 450
#extension GL_GOOGLE_include_directive : require

// Motion blur over the frame, before bloom is taken from it (docs/rendering-effects.md, "Motion blur"): each pixel's own
// by how far its surface sweeps, so what stands still is as sharp as the frame's, and what passes before it over that.
// Tested against the stencil, where post-processing leaves a pixel alone.
layout(set = 1, binding = 0) uniform sampler2D blurred;
layout(set = 1, binding = 1) uniform sampler2D sceneDepth;
layout(set = 1, binding = 2) uniform sampler2D sweeps;
layout(set = 1, binding = 3) uniform sampler2D passing;
layout(set = 1, binding = 4) uniform sampler2D tiles;

#include "post.glsl"

// post.parameters, x: a tile's side, in half-size pixels.
#include "post_pass.glsl"

layout(location = 0) out vec4 outColor;

// The least a pixel's own place counts for, so there is always something to take the mean of.
const float kLeastWeight = 0.01;

// The mean of a blur along a sweep about a place, which fills in between its taps, of the half-size pixels of the same
// surface as this one. At an edge the four are of the four pixels about the place, by how near it is to each, and none is
// taken between two.
vec4 Filled(sampler2D image, vec2 at, ivec2 of, vec2 sweep, vec3 here, bool edge)
{
	vec2 size = vec2(textureSize(image, 0));
	// From each half-size pixel to the next, so that four in a row have the four shares of the taps between them.
	bool gaps = SweepGaps(length(sweep)) > 0.0;
	if (!gaps && !edge)
		return textureLod(image, at / size, 0.0);
	vec2 spread = gaps ? sweep / max(abs(sweep.x), abs(sweep.y)) : vec2(0.0);
	vec2 corner = floor(at - 0.5);
	vec2 past = at - 0.5 - corner;
	vec4 sum = textureLod(image, (edge ? vec2(of) + 0.5 : at) / size, 0.0) * kLeastWeight;
	float weights = kLeastWeight;
	for (int index = 0; index < kSweepTurns; ++index)
	{
		vec2 place = at;
		float weight = 1.0;
		if (edge)
		{
			vec2 side = vec2(index & 1, index >> 1);
			vec2 nearness = mix(1.0 - past, past, side);
			weight = nearness.x * nearness.y;
			place = corner + side + 0.5;
		}
		place = clamp(place + (float(index) - 0.5 * float(kSweepTurns - 1)) * spread, vec2(0.5), size - 0.5);
		if (edge)
			place = floor(place) + 0.5;
		weight *= SweepTogether(texelFetch(sweeps, ivec2(place), 0).xyz, here);
		sum += textureLod(image, place / size, 0.0) * weight;
		weights += weight;
	}
	return sum / weights;
}

// Which of four half-size pixels is the nearest to a depth.
int Closest(vec3 about[4], float depth)
{
	int closest = 0;
	for (int index = 1; index < 4; ++index)
		closest = abs(about[index].z - depth) < abs(about[closest].z - depth) ? index : closest;
	return closest;
}

void main()
{
	outColor = vec4(0.0);
	ivec2 pixel = ivec2(gl_FragCoord.xy);
	vec2 reach = texelFetch(tiles, pixel / (2 * int(post.parameters.x)), 0).xy;
	if (length(reach) <= kDofSharpRadius)
		return;

	float depth = SweepDepth(texelFetch(sceneDepth, pixel, 0).r);
	vec2 at = 0.5 * gl_FragCoord.xy;
	ivec2 corner = ivec2(floor(at - 0.5));
	ivec2 last = textureSize(sweeps, 0) - 1;
	vec3 about[4];
	for (int index = 0; index < 4; ++index)
		about[index] = texelFetch(
		                   sweeps, clamp(corner + ivec2(index & 1, index >> 1), ivec2(0), last), 0)
		                   .xyz;

	// The one of them whose surface is the most this one's, whose sweep it takes. Where they are not all of one, it takes
	// the blur of that surface alone.
	int nearest = Closest(about, depth);
	vec3 here = vec3(about[nearest].xy, depth);
	bool edge = false;
	for (int index = 0; index < 4; ++index)
		edge = edge || SweepTogether(about[index], here) < 1.0;

	// The frame's edges are smoothed over many frames and the depth's are this one's, so the outermost pixels of what
	// moves may be told as what is behind them, and would stay as a sharp outline round its blur: they go with it.
	if (edge)
	{
		ivec2 most = textureSize(sceneDepth, 0) - 1;
		for (int index = 0; index < 4; ++index)
		{
			ivec2 aside = (index < 2 ? ivec2(1, 0) : ivec2(0, 1)) * (2 * (index & 1) - 1);
			depth = max(
			    depth, SweepDepth(texelFetch(sceneDepth, clamp(pixel + aside, ivec2(0), most), 0).r));
		}
		int nearer = Closest(about, depth);
		if (SweepBefore(about[nearer], here) > 0.0 && length(about[nearer].xy) > length(here.xy))
		{
			nearest = nearer;
			here = vec3(about[nearer].xy, depth);
		}
	}
	ivec2 of = clamp(corner + ivec2(nearest & 1, nearest >> 1), ivec2(0), last);

	bool passed = any(greaterThan(textureGather(passing, at / vec2(textureSize(passing, 0)), 3), vec4(0.0)));
	vec4 before = passed ? Filled(passing, at, of, reach, here, edge) : vec4(0.0);
	float share = DofBlend(length(here.xy));
	vec4 blur = share > 0.0 ? Filled(blurred, at, of, here.xy, here, edge) : vec4(0.0);
	share = blur.a > 0.0 ? share * (1.0 - before.a) : 0.0;
	vec3 colour = before.rgb;
	if (share > 0.0)
		colour += blur.rgb / blur.a * share;
	outColor = vec4(colour, before.a + share);
}
