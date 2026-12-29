#version 450
#extension GL_GOOGLE_include_directive : require

// The frame at half its size for depth of field's gather (docs/rendering-effects.md, "Depth of field"): each pixel the
// nearest of the four it stands for, its colour and, in the alpha, its circle (post.glsl's DofCircle), so a thing a pixel
// across is not lost, and those of the four that are blurred alike.
layout(set = 1, binding = 0) uniform sampler2D hdrColor;
layout(set = 1, binding = 1) uniform sampler2D sceneDepth;
layout(set = 1, binding = 2) uniform sampler2D lensLayers;
#include "lens.glsl"

// post.parameters, x: the focus in metres, y: the f-number.
#include "post_pass.glsl"

layout(location = 0) out vec4 outColor;

void main()
{
	ivec2 first = 2 * ivec2(gl_FragCoord.xy);
	ivec2 last = textureSize(sceneDepth, 0) - 1;
	vec3 lens = LensOf(post.parameters.x, post.parameters.y);
	vec4 four[4];
	float nearest = kDofMaxRadius;
	for (int index = 0; index < 4; ++index)
	{
		ivec2 pixel = min(first + ivec2(index & 1, index >> 1), last);
		four[index] = vec4(texelFetch(hdrColor, pixel, 0).rgb, CircleAt(pixel, lens));
		nearest = min(nearest, four[index].a);
	}
	vec3 colour = vec3(0.0);
	float weights = 0.0;
	for (int index = 0; index < 4; ++index)
	{
		float weight = DofAlike(four[index].a, nearest);
		colour += four[index].rgb * weight;
		weights += weight;
	}
	outColor = vec4(colour / weights, nearest);
}
