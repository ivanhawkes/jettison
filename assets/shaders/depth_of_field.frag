#version 450
#extension GL_GOOGLE_include_directive : require

#include "frame.glsl"
#include "post.glsl"

// Depth of field's blur (docs/rendering-effects.md, "Depth of field"), at half the frame's size: each
// pixel gathers the frame over its circle of confusion, from the resolved depth, each tap counted as
// far as its own circle reaches the pixel (post.glsl). The output pass mixes it over the frame by
// each pixel's own circle.
//
// shortcut: a pixel gathers over its own circle, so a blurred surface before the focus does not
// spread over a sharp one behind it, its silhouette staying hard; upgrade with a pass of each tile's
// widest near circle when a shot holds a near object out of focus over a sharp background.
layout(set = 1, binding = 0) uniform sampler2D hdrColor;
layout(set = 1, binding = 1) uniform sampler2D sceneDepth;

layout(push_constant) uniform Post
{
	// x: the focus in metres, y: the f-number.
	vec4 parameters;
	vec4 unused;
} post;

layout(location = 0) in vec2 fragUv;
layout(location = 0) out vec4 outColor;

float RadiusAt(vec2 uv, float infinityRadius)
{
	return DofRadius(
	    texture(sceneDepth, uv).r, frame.clusterDepth.x, post.parameters.x, infinityRadius);
}

void main()
{
	vec2 viewport = frame.clusterTile.zw;
	float infinityRadius = DofInfinityRadius(
	    post.parameters.y, post.parameters.x, frame.projection[1][1], viewport.y);
	float radius = RadiusAt(fragUv, infinityRadius);
	vec3 sum = texture(hdrColor, fragUv).rgb;
	float weights = 1.0;
	for (int index = 0; index < kDofSamples; ++index)
	{
		vec2 offset = DofDiscSample(index) * radius;
		vec2 uv = fragUv + offset / viewport;
		float weight = DofTapWeight(RadiusAt(uv, infinityRadius), length(offset));
		sum += texture(hdrColor, uv).rgb * weight;
		weights += weight;
	}
	outColor = vec4(sum / weights, 1.0);
}
