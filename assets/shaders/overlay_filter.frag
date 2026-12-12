#version 450
#extension GL_GOOGLE_include_directive : require

#include "colour.glsl"

// One step of a UI layer's composite (vulkan/OverlayRenderer.cpp): a full-screen triangle, within the
// scissor, from one of the overlay's targets into another, or onto a layer. The targets have the
// swapchain's format, so on an sRGB one they hold linear light, premultiplied.

// The steps, OverlayRenderer.cpp's FilterStep.
const uint kCopy = 0u;
const uint kOpacity = 1u;
const uint kColourMatrix = 2u;
const uint kBlur = 3u;
const uint kShadow = 4u;
const uint kMask = 5u;

// The furthest a blur reaches either side, in pixels: three standard deviations of 32 pixels, past
// which a wider blur is cut short. A CSS blur of a backdrop is a few pixels to a few tens.
const int kMaxBlurRadius = 96;

// How many standard deviations a blur reaches: past three a Gaussian's weight is under 1%.
const float kBlurReach = 3.0;

layout(set = 0, binding = 0) uniform sampler2D source;
layout(set = 1, binding = 0) uniform sampler2D mask;

layout(push_constant) uniform FilterStep
{
	// A colour matrix's, of the encoded colour premultiplied, its alpha the fourth component.
	mat4 matrix;
	// A shadow's colour: sRGB-encoded, alpha premultiplied.
	vec4 color;
	// What is read, in pixels: from xy to zw, exclusive; outside it the source is transparent.
	vec4 region;
	// A shadow's offset, or a blur's direction, a pixel along x or y.
	vec2 offset;
	// Opacity's factor, or a blur's standard deviation in pixels.
	float amount;
	uint step;
	// Non-zero when the targets encode sRGB, so they hold linear light.
	uint decodeSrgb;
} filterStep;

layout(location = 0) in vec2 fragUv;
layout(location = 0) out vec4 outColor;

vec4 Read(vec2 pixel)
{
	if (any(lessThan(pixel, filterStep.region.xy)) ||
	    any(greaterThanEqual(pixel, filterStep.region.zw)))
		return vec4(0.0);
	return textureLod(source, pixel / vec2(textureSize(source, 0)), 0.0);
}

// A colour matrix acts on the colour as a stylesheet gives it, encoded, as a browser's does.
vec3 Encoded(vec4 color)
{
	return filterStep.decodeSrgb != 0u && color.a > 0.0 ? LinearToSrgb(color.rgb / color.a) * color.a
	                                                     : color.rgb;
}

vec3 Decoded(vec3 rgb, float alpha)
{
	return filterStep.decodeSrgb != 0u && alpha > 0.0 ? SrgbToLinear(rgb / alpha) * alpha : rgb;
}

vec4 Blur(vec2 pixel)
{
	float sigma = filterStep.amount;
	int radius = min(int(ceil(kBlurReach * sigma)), kMaxBlurRadius);
	if (radius <= 0)
		return Read(pixel);
	vec4 sum = vec4(0.0);
	float total = 0.0;
	for (int offset = -radius; offset <= radius; ++offset)
	{
		float weight = exp(-float(offset * offset) / (2.0 * sigma * sigma));
		sum += Read(pixel + float(offset) * filterStep.offset) * weight;
		total += weight;
	}
	return sum / total;
}

void main()
{
	vec2 pixel = gl_FragCoord.xy;
	vec4 color = texelFetch(source, ivec2(pixel), 0);
	if (filterStep.step == kOpacity)
		color *= filterStep.amount;
	else if (filterStep.step == kColourMatrix)
	{
		vec3 rgb = (filterStep.matrix * vec4(Encoded(color), color.a)).rgb;
		color.rgb = Decoded(clamp(rgb, vec3(0.0), vec3(color.a)), color.a);
	}
	else if (filterStep.step == kBlur)
		color = Blur(pixel);
	else if (filterStep.step == kShadow)
		color = Read(pixel - filterStep.offset).a *
		        vec4(Decoded(filterStep.color.rgb, filterStep.color.a), filterStep.color.a);
	else if (filterStep.step == kMask)
		color *= texelFetch(mask, ivec2(pixel), 0).a;
	outColor = color;
}
