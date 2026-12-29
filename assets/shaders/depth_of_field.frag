#version 450
#extension GL_GOOGLE_include_directive : require

// Depth of field's blur (docs/rendering-effects.md, "Depth of field"), at half the frame's size, in two: each pixel
// over its own circle, each tap counted as far as its own reaches the pixel (post.glsl); and the near field, what a
// surface before the focus whose circle is wider spreads over it. depth_of_field_mix.frag lays them over the frame,
// and takes the mean of four pixels, among which the taps are shared out.
layout(set = 1, binding = 0) uniform sampler2D circles;
layout(set = 1, binding = 1) uniform sampler2D tiles;

#include "post.glsl"

// Each premultiplied by its alpha: how much of a pixel of this circle is its blur (DofBlend), and how much of the
// pixel the near field covers.
layout(location = 0) out vec4 outOwn;
layout(location = 1) out vec4 outNear;

// The colour filtered, but the circle a surface's own and none between two.
vec4 Tap(vec2 at, vec2 size)
{
	ivec2 texel = clamp(ivec2(at), ivec2(0), ivec2(size) - 1);
	return vec4(textureLod(circles, at / size, 0.0).rgb, texelFetch(circles, texel, 0).a);
}

void main()
{
	ivec2 texel = ivec2(gl_FragCoord.xy);
	vec2 size = vec2(textureSize(circles, 0));
	int place = (texel.x & 1) + 2 * (texel.y & 1);
	vec4 here = texelFetch(circles, texel, 0);
	float radius = abs(here.a);

	// A pixel before the focus is itself of the near field, as much of it as its surface fills of its circle: the rest is
	// what is seen past the surface's edge, and that is guessed at from what lies round it.
	outOwn = vec4(0.0);
	outNear = vec4(0.0);
	float blurred = DofBlend(radius);
	if (blurred > 0.0)
	{
		vec4 own = vec4(here.rgb, 1.0);
		vec4 behind = vec4(0.0);
		float seen = 0.0;
		for (int index = 0; index < kDofSamples; ++index)
		{
			vec2 offset = DofDiscSample(index, place) * radius;
			vec4 tap = Tap(gl_FragCoord.xy + 0.5 * offset, size);
			if (DofSpreads(here.a, tap.a))
			{
				// The nearest the most, and the brightest the least: a lamp beside the surface is not behind it.
				behind += vec4(tap.rgb, 1.0) /
				          ((1.0 + dot(offset, offset)) * (1.0 + max(tap.r, max(tap.g, tap.b))));
				seen += 1.0;
			}
			else if (!DofSpreads(tap.a, here.a))
				own += vec4(tap.rgb, 1.0) * DofReaches(abs(tap.a), length(offset));
		}
		vec4 filled = own / own.a * blurred;
		if (here.a < 0.0)
		{
			outNear = filled * own.a / (own.a + seen);
			if (seen > 0.0)
				outOwn = behind / behind.a * blurred;
		}
		else
			outOwn = filled;
	}

	vec4 near = vec4(0.0);
	float reach = texelFetch(tiles, texel / (kDofTile / 2), 0).r;
	if (DofSpreads(-reach, here.a))
		for (int index = 0; index < kDofSamples; ++index)
		{
			vec2 offset = DofDiscSample(index, place) * reach;
			vec4 tap = Tap(gl_FragCoord.xy + 0.5 * offset, size);
			if (DofSpreads(tap.a, here.a))
				near += vec4(tap.rgb, 1.0) * DofNearCover(-tap.a, length(offset), reach);
		}
	near /= max(near.a, 1.0);
	outNear = near + outNear * (1.0 - near.a);
}
