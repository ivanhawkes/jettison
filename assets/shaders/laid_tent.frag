#version 450
#extension GL_GOOGLE_include_directive : require

// The mean of what the laid-rays pass traced, by a tent over two squares of the scatter each way (water.frag), across and
// then down: wherever it stands each of a square's slopes has the same share of it, and goes over smoothly to its next. By
// a square alone each made steps of its size, which showed as the camera moved.
layout(set = 1, binding = 0) uniform sampler2D mirrors;
layout(set = 1, binding = 1) uniform sampler2D shades;

// post.parameters, xy: a texel the way it goes, in the images' coordinates.
#include "post_pass.glsl"

layout(location = 0) out vec4 outMirror;
layout(location = 1) out vec4 outShade;

void main()
{
	vec2 here = gl_FragCoord.xy / vec2(textureSize(mirrors, 0));
	outMirror = vec4(0.0);
	outShade = vec4(0.0);

	// Seven texels, by reads of two between them.
	for (int index = 0; index < 4; ++index)
	{
		float first = 2.0 * float(index) - 3.0;
		float one = (4.0 - abs(first)) / 16.0;
		float other = (4.0 - abs(first + 1.0)) / 16.0;
		float share = one + other;
		vec2 at = here + (first + other / share) * post.parameters.xy;
		outMirror += share * textureLod(mirrors, at, 0.0);
		outShade += share * textureLod(shades, at, 0.0);
	}
}
