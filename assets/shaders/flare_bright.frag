#version 450
#extension GL_GOOGLE_include_directive : require

// The light of the frame that flares in its lens, at an eighth of its size (docs/rendering-effects.md, "Lens flares"):
// the mean over every pixel of what each has past what flares, so that a light half behind a wall flares by half.
layout(set = 1, binding = 0) uniform sampler2D hdrColor;

#include "frame.glsl"
#include "post.glsl"

layout(location = 0) out vec4 outColor;

void main()
{
	vec2 size = vec2(textureSize(hdrColor, 0));
	vec2 corner = 8.0 * floor(gl_FragCoord.xy) + 1.0;
	vec3 sum = vec3(0.0);
	for (int y = 0; y < 4; ++y)
		for (int x = 0; x < 4; ++x)
			sum += FlareLight(textureLod(hdrColor, (corner + 2.0 * vec2(x, y)) / size, 0.0).rgb * exposure.shown);
	outColor = vec4(sum / (16.0 * exposure.shown) * FlareWithin(gl_FragCoord.xy, floor(size / 8.0)), 1.0);
}
