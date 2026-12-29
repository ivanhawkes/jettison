#version 450
#extension GL_GOOGLE_include_directive : require

// How far what is before the focus spreads its blur over each tile of the frame (docs/rendering-effects.md, "Depth of
// field"): the widest circle of it in the tile and those round it, a tile being as wide as the widest circle there is,
// so that nothing that reaches a pixel is missed, however thin (McGuire et al., "A Reconstruction Filter for Plausible
// Motion Blur", 2012; Jimenez, 2014).
layout(set = 1, binding = 0) uniform sampler2D circles;

#include "post.glsl"

layout(location = 0) out vec4 outColor;

void main()
{
	const int side = kDofTile / 2;
	ivec2 first = (ivec2(gl_FragCoord.xy) - 1) * side;
	vec2 size = vec2(textureSize(circles, 0));
	float nearest = 0.0;
	for (int y = 0; y < 3 * side; y += 2)
		for (int x = 0; x < 3 * side; x += 2)
		{
			// The corner the four texels gathered share.
			vec4 four = textureGather(circles, vec2(first + ivec2(x, y) + 1) / size, 3);
			nearest = min(nearest, min(min(four.x, four.y), min(four.z, four.w)));
		}
	outColor = vec4(-nearest, 0.0, 0.0, 0.0);
}
