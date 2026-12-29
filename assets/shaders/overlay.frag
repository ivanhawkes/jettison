#version 450
#extension GL_GOOGLE_include_directive : require

#include "colour.glsl"
#include "overlay.glsl"

layout(location = 0) in vec4 fragColor;
layout(location = 1) in vec2 fragUv;
layout(location = 0) out vec4 outColor;

#ifdef GRADIENT
// Built as overlay_gradient.frag: a CSS gradient, whose texture coordinates are pixels from the box
// it fills. Its stops' colours are sRGB-encoded with alpha premultiplied, as the vertex colours are,
// and mixed so, as a browser mixes them.
struct GradientStop
{
	vec4 color;
	// x: along the gradient, 0 at its start and 1 at its end.
	vec4 position;
};

layout(std430, set = 1, binding = 0) readonly buffer GradientStops
{
	GradientStop stops[];
};

const uint kLinear = 0u;
const uint kRadial = 1u;
const float kTurn = 6.28318530718;

// How far along the gradient a point is.
float GradientPosition(vec2 at)
{
	vec2 from = at - overlayDraw.gradientPoint;
	vec2 vector = overlayDraw.gradientVector;
	if (overlayDraw.gradientShape == kLinear)
		return dot(from, vector) / dot(vector, vector);
	if (overlayDraw.gradientShape == kRadial)
		return length(from * vector);
	// Conic: the turn clockwise from up, y being down, past the angle it starts at.
	return fract((atan(from.x, -from.y) - vector.x) / kTurn);
}

vec4 GradientColour(float position)
{
	uint first = overlayDraw.firstStop;
	uint last = first + overlayDraw.stopCount - 1u;
	float start = stops[first].position.x;
	float span = stops[last].position.x - start;
	if (overlayDraw.repeating != 0u && span > 0.0)
		position = start + mod(position - start, span);

	// Each stop's colour is reached at its position and kept past it, so the run of mixes leaves the
	// colour between the two stops either side; stops at one position make a hard edge.
	vec4 color = stops[first].color;
	for (uint stop = first + 1u; stop <= last; ++stop)
	{
		float from = stops[stop - 1u].position.x;
		float to = stops[stop].position.x;
		float weight =
		    to > from ? clamp((position - from) / (to - from), 0.0, 1.0) : step(to, position);
		color = mix(color, stops[stop].color, weight);
	}
	return color;
}
#else
// sRGB-encoded with alpha premultiplied, as the vertex colours are; white for an untextured draw.
layout(set = 0, binding = 0) uniform sampler2D overlayTexture;
#endif

void main()
{
	// Multiplied and filtered as encoded, as a browser does; blended premultiplied ("over").
#ifdef GRADIENT
	vec4 color = fragColor * GradientColour(GradientPosition(fragUv));
#else
	vec4 texel = texture(overlayTexture, fragUv);
	// A layer saved from an sRGB attachment, and a screen's image, are sampled as the linear light drawn into them, alpha
	// premultiplied: encoded here, alpha off and on again, as every other texture is.
	bool light = overlayDraw.savedLayer == 2u || (overlayDraw.savedLayer == 1u && overlayDraw.decodeSrgb != 0u);
	if (light && texel.a > 0.0)
		texel.rgb = LinearToSrgb(texel.rgb / texel.a) * texel.a;
	vec4 color = fragColor * texel;
#endif
	// An sRGB attachment encodes what is written to it, so the colour goes to it in linear light:
	// alpha off, decoded, alpha on again. The blend then mixes in linear light, where a browser mixes
	// encoded values, which leaves a half-covered edge of light text on dark a little brighter.
	if (overlayDraw.decodeSrgb != 0u && color.a > 0.0)
		color.rgb = SrgbToLinear(color.rgb / color.a) * color.a;
	outColor = color;
}
