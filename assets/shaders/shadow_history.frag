#version 450
#extension GL_GOOGLE_include_directive : require

#include "frame.glsl"
#include "soft_shadows.glsl"
#include "view.glsl"
#include "shadow_history.glsl"

// Soft shadows' third pass (docs/rendering.md, "Soft shadows"): the frame's rays into the mean of those before
// them and how many frames are in it, the fewer where the tiles about say the shadow has moved
// (shadow_history.glsl has how the two are kept). Built with LAMP as shadow_history_lamp, for a lamp's.
layout(set = 1, binding = 3) uniform sampler2D shadowRays;
layout(set = 1, binding = 4) uniform sampler2D shadowTiles;
#ifdef LAMP
layout(set = 1, binding = 5) uniform sampler2D shadowLamps;
#endif

// post.parameters, x: 1 where the last frame left a history.
#include "post_pass.glsl"

layout(location = 0) out uvec2 outHistory;

void main()
{
	ivec2 pixel = ivec2(gl_FragCoord.xy);
	float light = texelFetch(shadowRays, pixel, 0).x;
	float depth = texelFetch(sceneDepth, pixel, 0).r;
	outHistory = uvec2(uint(light * kWholeShadowLight + 0.5), 0u);
	uint lamp = 0u;
#ifdef LAMP
	lamp = LampNumber(texelFetch(shadowLamps, pixel, 0));
	if (lamp == 0u)
		return;
#endif
	if (depth <= 0.0)
		return;
	vec2 last = post.parameters.x != 0.0 ? LastShadow(pixel, depth, vec2(0.0), lamp) : vec2(0.0);
	vec2 tile = gl_FragCoord.xy / float(kShadowTile) / vec2(textureSize(shadowTiles, 0));
	float age = floor(min(last.y, kStillShadowFrames - 1.0) *
	                  ShadowKept(textureLod(shadowTiles, tile, 0.0).xyz));
	outHistory = uvec2(
	    uint(mix(last.x, light, 1.0 / (age + 1.0)) * kWholeShadowLight + 0.5),
	    PackShadowAge(age + 1.0, ViewDepthOfReversed(depth, frame.clusterDepth.x)));
}
