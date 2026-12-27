// Colour-space helpers. Lighting is done in linear light, the HDR target holds linear values, and
// sRGB encoding happens once, on the way to the swapchain: by the format when the swapchain is an
// sRGB format, and by LinearToSrgb when only a UNORM one was offered. In the subset of GLSL that GLM
// also accepts, since post.glsl, which the render suite compiles as C++, takes Luminance from here.

#ifndef JETTISON_COLOUR_GLSL
#define JETTISON_COLOUR_GLSL

vec3 LinearToSrgb(vec3 linear)
{
	vec3 low = linear * 12.92f;
	vec3 high = 1.055f * pow(linear, vec3(1.0f / 2.4f)) - 0.055f;
	return mix(high, low, lessThanEqual(linear, vec3(0.0031308f)));
}

// Rec. 709's luminance of a linear colour.
float Luminance(vec3 linear)
{
	return dot(linear, vec3(0.2126f, 0.7152f, 0.0722f));
}

vec3 SrgbToLinear(vec3 srgb)
{
	vec3 low = srgb / 12.92f;
	vec3 high = pow((srgb + 0.055f) / 1.055f, vec3(2.4f));
	return mix(high, low, lessThanEqual(srgb, vec3(0.04045f)));
}

// An encoded colour about to be rounded to 8 bits a channel, moved by a share of a step that differs from pixel to
// pixel, so that a slow gradient's rounding is spread over its neighbours and shows no steps. What is a step already
// stays it, for it is moved by less than half of one. The shares are the plastic number's sequence (Roberts, "The
// Unreasonable Effectiveness of Quasirandom Sequences", 2018), and do not move with time.
vec3 Dithered(vec3 encoded, ivec2 pixel)
{
	const float steps = 255.0f;
	const float moved = 0.98f;
	float share = fract(0.75487767f * float(pixel.x) + 0.56984029f * float(pixel.y));
	return clamp(encoded + (share - 0.5f) * moved / steps, 0.0f, 1.0f);
}

#endif
