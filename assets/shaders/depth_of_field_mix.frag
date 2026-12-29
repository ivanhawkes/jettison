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
layout(set = 1, binding = 5) uniform sampler2D tiles;
#include "lens.glsl"

// post.parameters, x: the focus in metres, y: the f-number, z: how much of the blur is shown.
#include "post_pass.glsl"

layout(location = 0) in vec2 fragUv;
layout(location = 0) out vec4 outColor;

// The mean of a blur of this radius about the pixel, which fills in between its taps.
vec4 Filled(sampler2D image, float radius)
{
	vec2 spread = DofFillSpread(radius) / vec2(textureSize(image, 0));
	vec4 sum = vec4(0.0);
	for (int y = -1; y <= 1; ++y)
		for (int x = -1; x <= 1; ++x)
			sum += textureLod(image, fragUv + vec2(x, y) * spread, 0.0);
	return sum / 9.0;
}

void main()
{
	float circle =
	    CircleAt(ivec2(gl_FragCoord.xy), LensOf(post.parameters.x, post.parameters.y));
	float reach = circle < 0.0 ? -circle : texelFetch(tiles, ivec2(gl_FragCoord.xy) / kDofTile, 0).r;
	vec4 near = reach > 0.0 ? Filled(nearField, reach) : vec4(0.0);
	// A pixel beside a near surface has some of that surface's own edge in it, so what is guessed to lie behind is shown.
	bool beside = DofSpreads(texelFetch(circles, ivec2(gl_FragCoord.xy) / 2, 0).a, circle);
	float share = beside ? 1.0 : DofBlend(abs(circle));
	vec4 own = share > 0.0 ? Filled(blurred, beside ? kDofMaxRadius : abs(circle)) : vec4(0.0);
	share = own.a > 0.0 ? share * (1.0 - near.a) : 0.0;
	vec3 colour = near.rgb;
	if (share > 0.0)
		colour += own.rgb / own.a * share;
	outColor = vec4(colour, near.a + share) * post.parameters.z;
}
