#version 450
#extension GL_GOOGLE_include_directive : require

#include "frame.glsl"
#include "soft_shadows.glsl"
#include "glossy.glsl"
#include "view.glsl"

// Glossy reflections' last two passes (docs/rendering.md, "Glossy reflections"), across and then down: the noise a
// young history has blurred, no wider than the lobe is seen there and among pixels of the same surface and lobe; and,
// down, the reflection laid over the frame, by the weight its surface gives it.
layout(set = 1, binding = 0) uniform sampler2D source;
layout(set = 1, binding = 1) uniform usampler2D surfaces;
layout(set = 1, binding = 2) uniform sampler2D sceneDepth;
layout(set = 1, binding = 3) uniform usampler2D glossyPixels;
layout(set = 1, binding = 4) uniform sampler2D glossyWeights;
layout(set = 1, binding = 5) uniform sampler2D glossyTiles;

// post.parameters, xy: where in a pixel its sample is; z: 1 in the pass down, 0 in the one across.
#include "post_pass.glsl"

layout(location = 0) out vec4 outLight;

// The least radius, in pixels, that reaches a neighbour.
const float kLeastBlur = 0.5;

// In how many ways the taps are moved.
const int kMovedTaps = 5;

// Whether this is the pass down where a ray is for more pixels than one, whose pixels lie between the history's texels.
#ifdef BETWEEN
const bool kBetween = true;
#else
const bool kBetween = false;
#endif

// The blur's deviation, as a share of its radius; and the least it is, in the history's texels, where a pixel lies
// between them.
const float kBlurDeviation = 0.5;
const float kBetweenTexels = 0.6;

// Over what any surface's alpha is, so the frame keeps its own (BlendMode::Reflected takes the lesser).
const float kNoMirror = 1000.0;

// How far a history's light reaches, of the way to the farthest: its alpha is the mean of one over its rays', and
// what is no such mean reaches no further than a ray is told to (ReachBehind divides by what is left of the way).
float ReachOf(vec4 light)
{
	return min(1.0 / max(light.a, 1.0), kMostReachShare);
}

// How much the reversed depth changes over a pixel that way, on the side it changes less.
float DepthStep(ivec2 pixel, ivec2 along, float depth)
{
	ivec2 last = ivec2(frame.clusterTile.zw) - 1;
	float before = depth - texelFetch(sceneDepth, max(pixel - along, ivec2(0)), 0).r;
	float after = texelFetch(sceneDepth, min(pixel + along, last), 0).r - depth;
	return abs(before) < abs(after) ? before : after;
}

void main()
{
	bool down = post.parameters.z != 0.0;
	int side = int(frame.glossy.z);
	int taps = int(frame.glossy.w);
	ivec2 size = ivec2(frame.clusterTile.zw);
	ivec2 last = (size + side - 1) / side - 1;

	// Across, a texel is of the pixel its ray was traced from; down, each of the frame's pixels is between texels.
	ivec2 here = ivec2(gl_FragCoord.xy);
	ivec2 within = TurnOfRay(int(frame.glossy.x), side);
	ivec2 pixel = down ? here : min(here * side + within, size - 1);
	uvec2 marked = texelFetch(glossyPixels, pixel, 0).xy;
	if (marked.y == 0u)
		discard;
	vec2 place = kBetween ? (vec2(pixel) + 0.5) / float(side) - 0.5 : vec2(here);
	ivec2 nearest = kBetween ? pixel / side : here;
	uint surface = texelFetch(surfaces, nearest, 0).x;

	// Between texels the nearest may be of another pixel of its square, no glossy one: it holds nothing, and the pass
	// across drew nothing into it. Then it is the first of the four about that holds something, and with none there is
	// nothing to lay over the frame.
	for (int index = 0; kBetween && surface == 0u && index < 4; ++index)
	{
		nearest = clamp(ivec2(floor(place)) + ivec2(index & 1, index >> 1), ivec2(0), last);
		surface = texelFetch(surfaces, nearest, 0).x;
	}
	if (surface == 0u)
		discard;
	vec4 light = texelFetch(source, nearest, 0);
	float depth = texelFetch(sceneDepth, pixel, 0).r;
	float lobe = PixelLobe(marked);
	vec2 tile = (vec2(pixel) + 0.5) / float(kGlossyTile) / vec2(textureSize(glossyTiles, 0));
	vec4 about = textureLod(glossyTiles, tile, 0.0);
	float noise =
	    about.w > 0.0 ? GlossyNoise(about.z / about.w, sqrt(about.y / about.w), SurfaceAge(surface)) : 1.0;
	float radius = GlossyBlurRadius(LobePixels(lobe, ReachOf(light), frame.environment.y), noise) / float(side);
	if (kBetween || radius * float(side) >= kLeastBlur)
	{
		vec3 normal = PixelNormal(marked);
		ivec2 along = down ? ivec2(0, 1) : ivec2(1, 0);
		vec2 gradient = vec2(along) * DepthStep(pixel, along, depth);
		if (kBetween)
			gradient.x = DepthStep(pixel, ivec2(1, 0), depth);
		radius = min(radius, kGlossyTapStride * float(taps));
		float stride = radius / float(taps);
		float middle = down ? place.y : place.x;
		if (kBetween)
			stride = max(stride, 1.0);

		// Few taps would weave a young history's noise into a cloth: each pixel's are moved on by its own share of the
		// way between them, another each frame, for the resolve to average.
		if (side > 1)
		{
			int moved = (here.x + 2 * here.y + 3 * int(frame.glossy.x)) % kMovedTaps - kMovedTaps / 2;
			middle += float(moved) / float(kMovedTaps) * max(stride - 1.0, 0.0);
		}
		float deviation = kBlurDeviation * radius;
		if (kBetween)
			deviation = max(deviation, kBetweenTexels);
		uint own = surface >> kSurfaceLobeShift;
		vec4 sum = vec4(0.0);
		float weights = 0.0;
		for (int tap = -taps; tap <= taps; ++tap)
		{
			int row = int(floor(middle + float(tap) * stride + 0.5));
			float off = float(row) - (down ? place.y : place.x);
			float near = GlossyBlurWeight(off, deviation);
			for (int column = 0; column < (kBetween ? 2 : 1); ++column)
			{
				ivec2 at = down ? ivec2(int(floor(place.x)) + column, row) : ivec2(row, here.y);
				uint there = texelFetch(surfaces, clamp(at, ivec2(0), last), 0).x;
				if (there == 0u)
					continue;
				float alike = 1.0;
				if (kBetween || there >> kSurfaceLobeShift != own)
					alike = AlikeLobes(lobe, normal, SurfaceLobe(there), SurfaceNormal(there));

				// Against the surface's own plane there, whose reversed depth is one over its distance.
				vec2 aside = vec2(kBetween ? at * side + within - pixel : (at - here) * side);
				float nearer = SurfaceDepth(there) * max(depth + dot(gradient, aside), 0.1 * depth) /
				               frame.clusterDepth.x;
				float weight = near * alike * (1.0 - abs(float(at.x) - place.x) * float(kBetween)) *
				               clamp(2.0 - abs(nearer - 1.0) / kSameDepthShare, 0.0, 1.0);
				sum += texelFetch(source, clamp(at, ivec2(0), last), 0) * weight;
				weights += weight;
			}
		}
		if (weights > 0.0)
			light = sum / weights;
	}
	outLight = light;
	if (!down)
		return;

	// Where the surface shows more of it than of its own colour, the frame's alpha has how far behind it stands
	// (view.glsl).
	float away = length(ViewPointAtDepth(
	    vec2(pixel) + post.parameters.xy, frame.clusterTile.zw,
	    vec2(frame.projection[0][0], frame.projection[1][1]),
	    ViewDepthOfReversed(depth, frame.clusterDepth.x)));
	bool shown = (marked.x & kGlossyShown) != 0u;
	outLight = vec4(
	    light.rgb * UnpackWeight(texelFetch(glossyWeights, pixel, 0).rgb),
	    shown ? -ReachBehind(ReachOf(light), away) * FollowedShare(lobe) : kNoMirror);
}
