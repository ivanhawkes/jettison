#version 450
#extension GL_GOOGLE_include_directive : require

// Each light that flares as the disc of the lens's opening (docs/rendering-effects.md, "Lens flares"), which its ghosts are
// images of.
layout(set = 1, binding = 0) uniform sampler2D bright;

#include "post.glsl"

layout(location = 0) out vec4 outColor;

void main()
{
	vec2 size = vec2(textureSize(bright, 0));
	vec3 sum = vec3(0.0);
	for (int index = 0; index < kFlareDiscTaps; ++index)
	{
		vec2 offset = DiscSpiral(index, kFlareDiscTaps) * (kFlareDisc * size.y);
		sum += textureLod(bright, (gl_FragCoord.xy + offset) / size, 0.0).rgb;
	}
	outColor = vec4(sum / float(kFlareDiscTaps), 1.0);
}
