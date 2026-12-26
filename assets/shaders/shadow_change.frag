#version 450
#extension GL_GOOGLE_include_directive : require

#include "frame.glsl"
#include "post_pass.glsl"
#include "soft_shadows.glsl"
#include "view.glsl"
#include "shadow_history.glsl"

// Soft shadows' second pass (docs/rendering.md, "Soft shadows"): for each tile of the frame's rays, whether the
// shadow there is still the history's (x, y, z: ShadowEvidence's mean), and how wide its edge is (w: the mean of
// the rays that were stopped, as a share of the widest blur).
layout(location = 0) out vec4 outTile;

void main()
{
	ivec2 first = ivec2(gl_FragCoord.xy) * kShadowTile;
	ivec2 size = ivec2(frame.clusterTile.zw);
	vec3 evidence = vec3(0.0);
	float width = 0.0;
	float stopped = 0.0;
	for (int y = 0; y < kShadowTile; ++y)
		for (int x = 0; x < kShadowTile; ++x)
		{
			ivec2 pixel = first + ivec2(x, y);
			if (any(greaterThanEqual(pixel, size)))
				continue;
			float depth = texelFetch(sceneDepth, pixel, 0).r;
			if (depth <= 0.0)
				continue;
			vec2 ray = texelFetch(shadowRays, pixel, 0).xy;
			if (ray.y > 0.0)
			{
				width += ray.y;
				stopped += 1.0;
			}
			vec2 last = LastShadow(pixel, depth, post.parameters.yz);
			if (last.y > 0.0)
				evidence += ShadowEvidence(ray.x, last.x, last.y);
		}
	outTile = vec4(evidence / float(kShadowTile * kShadowTile), width / max(stopped, 1.0));
}
