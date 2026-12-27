#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

#include "draw.glsl"
#include "fade_in.glsl"
#include "frame.glsl"
#include "material.glsl"
#include "mesh_tex_coords.glsl"

// Unlit: the surface is its own colour, at an intensity, whatever lights it or does not. For what
// is a light rather than lit by one - a beacon, a running light, a lit sign - and for what is
// shown rather than shaded. Its vertex stage is mesh.vert built with UNLIT.
const uint kColorTexture = 0u;

// rgb: colour, a: luminance in nits, multiplied by the texture and the vertex colour.
const uint kColor = 0u;

layout(location = 0) in vec4 fragColor;
layout(location = 9) flat in vec4 fragEmissiveScale;
// The share of the dither's range the draw draws (fade_in.glsl).
layout(location = 14) flat in vec2 fragFade;

layout(location = 0) out vec4 outColor;

// Its depth is the prepass's (PipelineCache.h's kDepthLaidConstant), which faded it out already.
layout(constant_id = 1) const bool kDepthLaid = false;

void main()
{
	// All of it is glow, so the instance's scale on its glow is on the whole colour.
	vec4 color = MaterialParameter(kColor) * fragEmissiveScale;
	vec4 texel = MaterialTexture(kColorTexture, MaterialTexCoord(kColorTexture));
	outColor = vec4(Exposed(texel.rgb * fragColor.rgb * color.rgb * color.a), texel.a);
	// Last, so every derivative above is taken with the whole quad.
	if (!kDepthLaid && FadedOut(fragFade))
		discard;
}
