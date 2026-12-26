#version 450
#extension GL_GOOGLE_include_directive : require

#include "frame.glsl"
#include "soft_shadows.glsl"
#include "glossy.glsl"
#include "view.glsl"

// Glossy reflections' last pass (docs/rendering.md, "Glossy reflections"), across and then down: the noise a young
// history has blurred, no wider than the lobe is seen there and among pixels of the same surface and lobe; and, down,
// the reflection laid over the frame, by the weight its surface gives it.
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

// Over what any surface's alpha is, so the frame keeps its own (BlendMode::Reflected takes the lesser).
const float kNoMirror = 1000.0;

void main()
{
	ivec2 pixel = ivec2(gl_FragCoord.xy);
	uint surface = texelFetch(surfaces, pixel, 0).x;
	if (surface == 0u)
		discard;
	vec4 light = texelFetch(source, pixel, 0);
	float reach = 1.0 / max(light.a, 1.0);
	float depth = texelFetch(sceneDepth, pixel, 0).r;
	float lobe = SurfaceLobe(surface);
	vec2 tile = gl_FragCoord.xy / float(kGlossyTile) / vec2(textureSize(glossyTiles, 0));
	vec4 about = textureLod(glossyTiles, tile, 0.0);
	float noise = GlossyNoise(about.z, about.y, SurfaceAge(surface) / (frame.glossy.z * frame.glossy.z));
	float radius = GlossyBlurRadius(LobePixels(lobe, reach, frame.environment.y), noise);
	if (radius >= kLeastBlur)
	{
		vec3 normal = SurfaceNormal(surface);
		ivec2 last = ivec2(frame.clusterTile.zw) - 1;
		ivec2 along = post.parameters.z != 0.0 ? ivec2(0, 1) : ivec2(1, 0);
		float before = depth - texelFetch(sceneDepth, max(pixel - along, ivec2(0)), 0).r;
		float after = texelFetch(sceneDepth, min(pixel + along, last), 0).r - depth;
		float gradient = abs(before) < abs(after) ? before : after;
		int taps = int(frame.glossy.w);
		radius = min(radius, kGlossyTapStride * float(taps));
		float stride = radius / float(taps);
		uint own = surface >> kSurfaceLobeShift;
		vec3 sum = vec3(0.0);
		float weights = 0.0;
		for (int tap = -taps; tap <= taps; ++tap)
		{
			int off = int(floor(float(tap) * stride + 0.5));
			ivec2 at = clamp(pixel + along * off, ivec2(0), last);
			uint there = texelFetch(surfaces, at, 0).x;
			if (there == 0u)
				continue;
			float expected = ViewDepthOfReversed(
			    max(depth + gradient * float(off), 0.1 * depth), frame.clusterDepth.x);
			float alike = there >> kSurfaceLobeShift == own
			                  ? 1.0
			                  : AlikeLobes(lobe, normal, SurfaceLobe(there), SurfaceNormal(there));
			float weight = GlossyBlurWeight(tap, taps) * alike *
			               clamp(2.0 - abs(SurfaceDepth(there) / expected - 1.0) / kSameDepthShare, 0.0, 1.0);
			sum += texelFetch(source, at, 0).rgb * weight;
			weights += weight;
		}
		if (weights > 0.0)
			light.rgb = sum / weights;
	}
	outLight = light;
	if (post.parameters.z == 0.0)
		return;

	// Where the surface shows more of it than of its own colour, the frame's alpha has how far behind it stands
	// (view.glsl).
	float away = length(ViewPointAtDepth(
	    vec2(pixel) + post.parameters.xy, frame.clusterTile.zw,
	    vec2(frame.projection[0][0], frame.projection[1][1]),
	    ViewDepthOfReversed(depth, frame.clusterDepth.x)));
	bool shown = (texelFetch(glossyPixels, pixel, 0).x & kGlossyShown) != 0u;
	outLight = vec4(
	    light.rgb * UnpackWeight(texelFetch(glossyWeights, pixel, 0).rgb),
	    shown ? -ReachBehind(reach, away) * FollowedShare(lobe) : kNoMirror);
}
