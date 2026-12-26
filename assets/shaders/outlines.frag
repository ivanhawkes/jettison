#version 450
#extension GL_GOOGLE_include_directive : require

#include "frame.glsl"
#include "outlines.glsl"
#include "post.glsl"
#include "prepass_targets.glsl"
#ifdef MOTION
#include "motion.glsl"
#include "temporal.glsl"
#endif

// The outlines over the frame (docs/rendering-effects.md, "Outlines"), tested against the stencil so that
// the hardware skips every opaque pixel of an outlined shape, of the cockpit and of what
// post-processing leaves alone before it is shaded. A pixel is of an outlined shape where its object ID
// names an outline, as a transparent part's does, whose stencil is what is behind it. A pixel beside
// one is on the selected's line, in the colour of the outline its neighbour's ID names; and a pixel
// within a targeted shape's glow, by the jump flood, takes the glow's light, fading over its width.
// Built with MOTION as outlines_motion, the same pixels' movement (motion.glsl): the shape's, not that of what
// the outline is over.
layout(set = 1, binding = 0) uniform usampler2D nearestSeed;
layout(set = 1, binding = 1) uniform PrepassTarget objectIds;

layout(location = 0) in vec2 fragUv;
#ifdef MOTION
layout(location = 0) out vec4 outMotion;

void Draw(Outline outline, vec4 colour)
{
	if (colour == vec4(0.0))
		discard;
	vec2 pixel = gl_FragCoord.xy - jitter.xy;
	vec2 scale = vec2(frame.projection[0][0], frame.projection[1][1]);
	mat3 fromView = transpose(mat3(frame.view));
	vec3 now = fromView * ViewPointAtDepth(pixel, frame.clusterTile.zw, scale, outline.style.z);
	outMotion = Overlaid(MotionOf(
	    pixel, frame.clusterDepth.x / outline.style.z, frame.clusterTile.zw, scale, frame.clusterDepth.x, fromView,
	    (outline.lastFromNow * vec4(now, 1.0)).xyz - now, lastViewProjection, outline.style.w));
}
#else
// Premultiplied: the line covers what is there, and the glow adds to it.
layout(location = 0) out vec4 outColor;

void Draw(Outline outline, vec4 colour)
{
	outColor = colour;
}
#endif

uint OutlineAt(ivec2 pixel)
{
	return ObjectOutline(texelFetch(objectIds, pixel, 0).r);
}

void main()
{
	ivec2 pixel = ivec2(gl_FragCoord.xy);
	if (OutlineAt(pixel) != 0u)
		discard;
	ivec2 last = ivec2(frame.clusterTile.zw) - 1;
	const ivec2 neighbours[4] = ivec2[4](ivec2(1, 0), ivec2(-1, 0), ivec2(0, 1), ivec2(0, -1));
	for (int index = 0; index < 4; ++index)
	{
		ivec2 at = clamp(pixel + neighbours[index], ivec2(0), last);
		uint outline = OutlineAt(at);
		if (outline != 0u && outlines[outline - 1u].style.x == kOutlineSelected)
		{
			Outline line = outlines[outline - 1u];
			Draw(line, vec4(line.color.rgb * line.color.a, 1.0));
			return;
		}
	}
	// The flood runs only in a frame with a glow; otherwise its targets hold nothing of this frame's.
	uvec2 seed = frame.effects.z != 0u ? texelFetch(nearestSeed, pixel, 0).rg : uvec2(kNoSeed);
	if (seed.x != kNoSeed)
	{
		uint outline = OutlineAt(ivec2(seed));
		if (outline != 0u)
		{
			Outline shape = outlines[outline - 1u];
			float strength = GlowFalloff(distance(vec2(seed), vec2(pixel)), shape.style.y);
			Draw(shape, vec4(shape.color.rgb * (shape.color.a * strength), 0.0));
			return;
		}
	}
	discard;
}
