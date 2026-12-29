#version 450
#extension GL_GOOGLE_include_directive : require

// Depth of field's blur over the frame, before bloom is taken from it (docs/rendering-effects.md, "Depth of field"):
// how much of it by each pixel's own circle, so an edge in focus is as sharp as the frame's, or by the near field's
// cover. Tested against the stencil, where post-processing leaves a pixel alone.
layout(set = 1, binding = 0) uniform sampler2D blurred;
layout(set = 1, binding = 1) uniform sampler2D sceneDepth;
layout(set = 1, binding = 2) uniform sampler2D lensLayers;
#include "lens.glsl"

// post.parameters, x: the focus in metres, y: the f-number, z: how much of the blur is shown.
#include "post_pass.glsl"

layout(location = 0) in vec2 fragUv;
layout(location = 0) out vec4 outColor;

void main()
{
	float circle = CircleAt(fragUv, LensOf(post.parameters.x, post.parameters.y));
	vec4 blur = textureLod(blurred, fragUv, 0.0);
	outColor = vec4(blur.rgb, DofShown(abs(circle), blur.a) * post.parameters.z);
}
