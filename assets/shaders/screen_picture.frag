#version 450
#extension GL_GOOGLE_include_directive : require

#include "colour.glsl"

// A film's picture into a screen in the world (vulkan/ScreenRenderer.cpp), over the part of it the
// picture is fitted to: its luma and colour differences read from planes of their own sizes, made
// red, green and blue by the matrix its colour asks for, and written as light, since the screen's
// image encodes sRGB itself. The values a film holds are encoded already; they are taken as sRGB's,
// which BT.709's curve is close to.
layout(set = 0, binding = 0) uniform sampler2D planes[3];

layout(push_constant) uniform Picture
{
	// From luma, blue difference, red difference and 1, as sampled, to encoded red, green and blue.
	mat4 toRgb;
} picture;

layout(location = 0) in vec2 fragUv;
layout(location = 0) out vec4 outColor;

void main()
{
	const vec4 sampled = vec4(
	    texture(planes[0], fragUv).r, texture(planes[1], fragUv).r, texture(planes[2], fragUv).r, 1.0);
	const vec3 encoded = clamp((picture.toRgb * sampled).rgb, 0.0, 1.0);
	outColor = vec4(SrgbToLinear(encoded), 1.0);
}
