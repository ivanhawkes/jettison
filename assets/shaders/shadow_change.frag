#version 450
#extension GL_GOOGLE_include_directive : require

#include "soft_shadows.glsl"

// Soft shadows' second pass (docs/rendering.md, "Soft shadows"): for each tile of the frame's rays, whether the
// shadow there is still the history's (x, y, z: ShadowEvidence's mean), and how wide its edge is (w: the mean of
// the rays that were stopped, as a share of the widest blur).

// x: the ray's light; y: its shadow's edge; z, w: the history it is held against and its frames (shadow_rays.frag).
layout(set = 1, binding = 0) uniform sampler2D shadowRays;

layout(location = 0) out vec4 outTile;

void main()
{
	ivec2 first = ivec2(gl_FragCoord.xy) * kShadowTile;
	ivec2 size = textureSize(shadowRays, 0);
	vec3 evidence = vec3(0.0);
	float width = 0.0;
	float stopped = 0.0;
	for (int y = 0; y < kShadowTile; ++y)
		for (int x = 0; x < kShadowTile; ++x)
		{
			ivec2 pixel = first + ivec2(x, y);
			if (any(greaterThanEqual(pixel, size)))
				continue;
			vec4 ray = texelFetch(shadowRays, pixel, 0);
			if (ray.y > 0.0)
			{
				width += ray.y;
				stopped += 1.0;
			}
			if (ray.w > 0.0)
				evidence += ShadowEvidence(ray.x, ray.z, ray.w * kStillShadowFrames);
		}
	outTile = vec4(evidence / float(kShadowTile * kShadowTile), width / max(stopped, 1.0));
}
