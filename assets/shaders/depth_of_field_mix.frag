#version 450
#extension GL_GOOGLE_include_directive : require

// Depth of field's blur over the frame, before bloom is taken from it (docs/rendering-effects.md, "Depth of field"):
// each pixel's own by its circle, so an edge in focus is as sharp as the frame's, and the near field over that by its
// cover. Tested against the stencil, where post-processing leaves a pixel alone.
layout(set = 1, binding = 0) uniform sampler2D blurred;
layout(set = 1, binding = 1) uniform sampler2D sceneDepth;
layout(set = 1, binding = 2) uniform sampler2D lensLayers;
layout(set = 1, binding = 3) uniform sampler2D nearField;
layout(set = 1, binding = 4) uniform sampler2D circles;
#include "lens.glsl"

// post.parameters, x: the focus in metres, y: the f-number, z: how much of the blur is shown.
#include "post_pass.glsl"

layout(location = 0) in vec2 fragUv;
layout(location = 0) out vec4 outColor;

// The mean about the pixel of two by two of the half-size ones, wherever it lies among them, which is as much of each
// of the four that share the taps out.
vec4 FourOf(sampler2D image)
{
	vec2 texel = 0.5 / vec2(textureSize(image, 0));
	return 0.25 * (textureLod(image, fragUv - texel, 0.0) + textureLod(image, fragUv + texel, 0.0) +
	               textureLod(image, fragUv + vec2(texel.x, -texel.y), 0.0) +
	               textureLod(image, fragUv + vec2(-texel.x, texel.y), 0.0));
}

void main()
{
	float circle =
	    CircleAt(ivec2(gl_FragCoord.xy), LensOf(post.parameters.x, post.parameters.y));
	vec4 near = FourOf(nearField);
	// A pixel beside a near surface has some of that surface's own edge in it, so what is guessed to lie behind is shown.
	bool beside = DofSpreads(texelFetch(circles, ivec2(gl_FragCoord.xy) / 2, 0).a, circle);
	float share = beside ? 1.0 : DofBlend(abs(circle));
	vec4 own = share > 0.0 ? FourOf(blurred) : vec4(0.0);
	share = own.a > 0.0 ? share * (1.0 - near.a) : 0.0;
	vec3 colour = near.rgb;
	if (share > 0.0)
		colour += own.rgb / own.a * share;
	outColor = vec4(colour, near.a + share) * post.parameters.z;
}
