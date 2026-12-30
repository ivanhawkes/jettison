#version 450
#extension GL_GOOGLE_include_directive : require

// The longest sweep in each tile of the frame and those round it (docs/rendering-effects.md, "Motion blur"), a tile being
// as wide as the longest there is, so that nothing that passes over a pixel is missed (McGuire et al., "A
// Reconstruction Filter for Plausible Motion Blur", 2012). In two: of the pixels of each tile, then of nine tiles.
layout(set = 1, binding = 0) uniform sampler2D sweeps;

// post.parameters, of what is read, x: the texels to each step here, y: a side of the square looked at, z: how far before
// its own that begins.
#include "post_pass.glsl"

layout(location = 0) out vec4 outColor;

void main()
{
	int side = int(post.parameters.y);
	ivec2 first = ivec2(gl_FragCoord.xy) * int(post.parameters.x) - int(post.parameters.z);
	vec2 size = vec2(textureSize(sweeps, 0));
	vec2 longest = vec2(0.0);
	for (int y = 0; y < side; y += 2)
		for (int x = 0; x < side; x += 2)
		{
			// The corner the four texels gathered share, none of them outside the square.
			ivec2 at = min(ivec2(x, y), max(side - 2, 0));
			vec2 corner = vec2(first + at + 1) / size;
			vec4 across = textureGather(sweeps, corner, 0);
			vec4 down = textureGather(sweeps, corner, 1);
			for (int index = 0; index < 4; ++index)
			{
				vec2 sweep = vec2(across[index], down[index]);
				if (dot(sweep, sweep) > dot(longest, longest))
					longest = sweep;
			}
		}
	outColor = vec4(longest, 0.0, 0.0);
}
