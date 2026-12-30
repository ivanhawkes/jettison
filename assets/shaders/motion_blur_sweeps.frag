#version 450
#extension GL_GOOGLE_include_directive : require

// How far each pixel of the frame, at half its size, sweeps while the shutter is open (docs/rendering-effects.md,
// "Motion blur"): of the four pixels each stands for, the nearest one's, with its depth (post.glsl's SweepDepth). It is
// taken before anything else is drawn over the prepass's motion.
layout(set = 1, binding = 0) uniform sampler2D sceneMotion;
layout(set = 1, binding = 1) uniform sampler2D sceneDepth;

#include "frame.glsl"
#include "motion.glsl"
#include "post.glsl"

// post.parameters, x: the share of the frame the shutter is open for, y: the longest sweep, in pixels.
#include "post_pass.glsl"

layout(location = 0) out vec4 outColor;

void main()
{
	ivec2 first = 2 * ivec2(gl_FragCoord.xy);
	ivec2 last = textureSize(sceneDepth, 0) - 1;
	float nearest = -1.0;
	ivec2 at = first;
	for (int index = 0; index < 4; ++index)
	{
		ivec2 pixel = min(first + ivec2(index & 1, index >> 1), last);
		float depth = texelFetch(sceneDepth, pixel, 0).r;
		if (depth > nearest)
		{
			nearest = depth;
			at = pixel;
		}
	}
	vec4 motion = texelFetch(sceneMotion, at, 0);
	if (nearest <= 0.0 && !IsOverlaid(motion))
		motion = SkyMotionOf(
		    vec2(at) + 0.5, frame.clusterTile.zw, vec2(frame.projection[0][0], frame.projection[1][1]),
		    transpose(mat3(frame.view)), lastViewProjection, 0.0);
	outColor = vec4(
	    SweepOf(motion.xy, post.parameters.x, post.parameters.y), SweepDepth(nearest), 0.0);
}
