#version 450
#extension GL_GOOGLE_include_directive : require

// What a lens makes of the lights that flare in it (docs/rendering-effects.md, "Lens flares"): ghosts, a light mirrored
// between two of its glasses and so on the line from it through the frame's middle (after Chapman, "Pseudo Lens Flare",
// 2013); a halo, a ring about the light; and a streak across. Added to the light bloom has spread.
layout(set = 1, binding = 0) uniform sampler2D bright;
layout(set = 1, binding = 1) uniform sampler2D discs;

#include "post.glsl"

// post.parameters, x: how strong the flares are, over the bloom's share of the frame.
#include "post_pass.glsl"

layout(location = 0) in vec2 fragUv;
layout(location = 0) out vec4 outColor;

// Each ghost's colour, by the coating of the glasses it is mirrored in, and how many times nearer the middle than its
// light it is, below 0 on the other side of it: and as many times smaller than the lens's opening.
const int kGhosts = 5;
const vec4 kGhost[kGhosts] = vec4[kGhosts](
    vec4(0.35, 0.55, 0.30, -2.7), vec4(0.55, 0.32, 0.12, -1.6), vec4(0.16, 0.30, 0.42, -0.75),
    vec4(0.40, 0.20, 0.42, 3.4), vec4(0.10, 0.22, 0.16, -0.45));
const float kGhostShare = 0.12;
// How much further apart a ghost's red and blue are than its middle, as glass bends each.
const float kGhostFringe = 0.012;
// The halo: its radius, as a share of the frame's height, how much wider its red is than its middle and its blue narrower,
// and the taps about it, no further apart than a light's disc is wide.
const float kHaloRadius = 0.2;
const float kHaloFringe = 0.12;
const float kHaloShare = 0.08;
const int kHaloTaps = 24;
// The streak: how far it goes each way, as a share of the frame's width, in how many taps, and its colour.
const float kStreakLength = 0.18;
const int kStreakTaps = 48;
const float kStreakFalloff = 4.0;
const vec3 kStreak = vec3(0.30, 0.45, 0.85) * 0.024;

// Nothing flares from beyond the frame.
float Channel(vec2 at, int channel)
{
	if (any(lessThan(at, vec2(0.0))) || any(greaterThan(at, vec2(1.0))))
		return 0.0;
	return textureLod(discs, at, 0.0)[channel];
}

void main()
{
	vec2 size = vec2(textureSize(bright, 0));
	vec2 fromMiddle = fragUv - 0.5;
	vec3 light = vec3(0.0);
	for (int index = 0; index < kGhosts; ++index)
	{
		vec2 at = fromMiddle * kGhost[index].w;
		vec3 ghost = vec3(
		    Channel(0.5 + at * (1.0 - kGhostFringe), 0), Channel(0.5 + at, 1),
		    Channel(0.5 + at * (1.0 + kGhostFringe), 2));
		light += ghost * kGhost[index].rgb * kGhostShare;
	}

	vec3 halo = vec3(0.0);
	for (int index = 0; index < kHaloTaps; ++index)
	{
		float angle = float(index) * kTwoPi / float(kHaloTaps);
		vec2 about = vec2(cos(angle) * size.y / size.x, sin(angle)) * kHaloRadius;
		halo += vec3(
		    Channel(fragUv + about * (1.0 + kHaloFringe), 0), Channel(fragUv + about, 1),
		    Channel(fragUv + about * (1.0 - kHaloFringe), 2));
	}
	light += halo * (kHaloShare / float(kHaloTaps));

	vec3 streak = textureLod(bright, fragUv, 0.0).rgb;
	for (int index = 1; index <= kStreakTaps; ++index)
	{
		float along = float(index) / float(kStreakTaps);
		vec2 offset = vec2(along * kStreakLength, 0.0);
		streak += (textureLod(bright, fragUv + offset, 0.0).rgb + textureLod(bright, fragUv - offset, 0.0).rgb) *
		          (exp(-kStreakFalloff * along) * (1.0 - along));
	}
	light += streak * kStreak;
	outColor = vec4(light * post.parameters.x, 1.0);
}
