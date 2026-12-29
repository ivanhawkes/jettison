#version 450
#extension GL_GOOGLE_include_directive : require

// Depth of field's blur (docs/rendering-effects.md, "Depth of field"), at half the frame's size: each
// pixel gathers the frame over its circle of confusion, from its depth, each tap counted as
// far as its own circle reaches the pixel (post.glsl), and a surface before it whose circle is wider
// spreads over it beyond its own circle: the near field. The alpha is how much of the pixel the near
// field covers. depth_of_field_mix.frag mixes the blur over the frame by each pixel's own circle and that
// cover.
//
// shortcut: how far a near surface reaches is found by probes, so a near surface narrower than the
// gaps between them is missed by a pixel it would spread over, and keeps a hard silhouette there;
// upgrade with a pass of each tile's widest near circle when a shot holds such a one.
layout(set = 1, binding = 0) uniform sampler2D hdrColor;
layout(set = 1, binding = 1) uniform sampler2D sceneDepth;
layout(set = 1, binding = 2) uniform sampler2D lensLayers;
#include "lens.glsl"

// post.parameters, x: the focus in metres, y: the f-number.
#include "post_pass.glsl"

layout(location = 0) in vec2 fragUv;
layout(location = 0) out vec4 outColor;

void main()
{
	vec2 viewport = frame.clusterTile.zw;
	vec3 lens = LensOf(post.parameters.x, post.parameters.y);
	float circle = CircleAt(fragUv, lens);
	float radius = abs(circle);

	vec3 own = texture(hdrColor, fragUv).rgb;
	float ownWeights = 1.0;
	for (int index = 0; index < kDofSamples; ++index)
	{
		vec2 offset = DofDiscSample(index) * radius;
		vec2 uv = fragUv + offset / viewport;
		float weight = DofTapWeight(abs(CircleAt(uv, lens)), length(offset));
		own += texture(hdrColor, uv).rgb * weight;
		ownWeights += weight;
	}
	own /= ownWeights;

	// The near field reaches as far as the widest circle of a nearer surface about the pixel, whether
	// or not the probe that finds it is within that circle: the taps are, where it reaches.
	float reach = radius;
	for (int index = 0; index < kDofNearProbes; ++index)
	{
		vec2 uv = fragUv + DiscSpiral(index, kDofNearProbes) * kDofMaxRadius / viewport;
		float probe = CircleAt(uv, lens);
		if (DofSpreads(probe, circle))
			reach = max(reach, -probe);
	}
	vec3 near = vec3(0.0);
	float cover = 0.0;
	if (reach > radius)
		for (int index = 0; index < kDofSamples; ++index)
		{
			vec2 offset = DofDiscSample(index) * reach;
			float distance = length(offset);
			vec2 uv = fragUv + offset / viewport;
			float tap = CircleAt(uv, lens);
			if (distance > radius && DofSpreads(tap, circle))
			{
				float weight = DofNearCover(-tap, distance, reach);
				near += texture(hdrColor, uv).rgb * weight;
				cover += weight;
			}
		}
	outColor = vec4(cover > 0.0 ? mix(own, near / cover, min(cover, 1.0)) : own, min(cover, 1.0));
}
