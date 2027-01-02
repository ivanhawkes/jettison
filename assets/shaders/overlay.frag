#version 450
#extension GL_GOOGLE_include_directive : require

#include "colour.glsl"
#include "overlay.glsl"

// At the pixel's middle, and not within what is covered of it (centroid): along a picture's diagonal, where
// each of its two triangles covers a part, that would take the texels from two places.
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

// Under what a length is taken to be this, so that nothing is divided by 0; and past every position.
const float kLeastLength = 1e-6;
const float kFar = 1e9;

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

// How much of the gradient a pixel takes in there, straight up the slope.
float GradientWidth(vec2 at)
{
	vec2 from = at - overlayDraw.gradientPoint;
	vec2 vector = overlayDraw.gradientVector;
	vec2 slope;
	if (overlayDraw.gradientShape == kLinear)
		slope = vector / dot(vector, vector);
	else if (overlayDraw.gradientShape == kRadial)
		slope = from * vector * vector / max(length(from * vector), kLeastLength);
	else
		slope = vec2(-from.y, from.x) / max(dot(from, from) * kTurn, kLeastLength);
	return length(vec2(dot(slope, dFdx(at)), dot(slope, dFdy(at))));
}

// The colour at a position, where a pixel is so wide. One that comes round again does so at the ends of
// around, and a hard edge there is for GradientColour.
vec4 ColourAt(float position, float width, vec2 around)
{
	uint first = overlayDraw.firstStop;
	uint last = first + overlayDraw.stopCount - 1u;

	// Each stop's colour is reached at its position and kept past it, so the run of mixes leaves the
	// colour between the two stops either side; stops at one position make a hard edge, which is mixed
	// across the one pixel it goes through, by how much of it lies past the edge.
	vec4 color = stops[first].color;
	for (uint stop = first + 1u; stop <= last; ++stop)
	{
		float from = stops[stop - 1u].position.x;
		float to = stops[stop].position.x;
		float weight;
		if (to - from > width)
			weight = clamp((position - from) / (to - from), 0.0, 1.0);
		else if (to <= around.x)
			weight = 1.0;
		else if (from >= around.y)
			weight = 0.0;
		else
			weight = clamp((position - 0.5 * (from + to)) / width + 0.5, 0.0, 1.0);
		color = mix(color, stops[stop].color, weight);
	}
	return color;
}

vec4 GradientColour(vec2 at)
{
	float position = GradientPosition(at);
	float width = max(GradientWidth(at), kLeastLength);
	float start = stops[overlayDraw.firstStop].position.x;
	float end = stops[overlayDraw.firstStop + overlayDraw.stopCount - 1u].position.x;
	vec2 around = vec2(0.0, 1.0);
	if (overlayDraw.repeating != 0u && end > start)
	{
		around = vec2(start, end);
		position = start + mod(position - start, end - start);
	}
	else if (overlayDraw.gradientShape <= kRadial)
		return ColourAt(position, width, vec2(-kFar, kFar));

	// Where its end meets its start again is an edge as any hard one.
	width = min(width, 0.5 * (around.y - around.x));
	vec4 color = ColourAt(position, width, around);
	float past = (position - around.x) / width;
	float before = (around.y - position) / width;
	if (past < 0.5)
		return mix(ColourAt(around.y, width, around), color, past + 0.5);
	if (before < 0.5)
		return mix(ColourAt(around.x, width, around), color, before + 0.5);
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
	vec4 color = fragColor * GradientColour(fragUv);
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
