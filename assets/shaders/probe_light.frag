#version 460
#extension GL_GOOGLE_include_directive : require

#include "frame.glsl"
#include "post.glsl"
#define PROBE_WAYS 4
#include "light_reach.glsl"

// The light by probes on the opaque surfaces (docs/rendering.md, "Rooms lit by probes"), before the opaque pass shades: of one
// pixel in each two by two, by the prepass's normal, for every way that is near it (probe.glsl's ProbeLightAlong). The lit
// programs read it where what they shade is that surface (lighting.glsl's LaidProbes).
layout(set = 1, binding = 0) uniform sampler2D sceneDepth;
layout(set = 1, binding = 1) uniform sampler2D sceneNormals;
#include "surface_plane.glsl"

// post.more, xy: where in a pixel the frame samples it.
#include "post_pass.glsl"

layout(location = 0) in vec2 fragUv;
layout(location = 0) out vec4 outLight;
// Red and blue over the luminance, the probes' share, and the view depth.
layout(location = 1) out vec4 outPlace;

void main()
{
	outLight = vec4(0.0);
	outPlace = vec4(0.0);

	// The nearest of the four and the furthest by turns, so that of two surfaces that meet there each has a place near by.
	ivec2 cell = ivec2(gl_FragCoord.xy);
	bool nearest = ((cell.x + cell.y) & 1) == 0;
	ivec2 last = ivec2(frame.clusterTile.zw) - 1;
	ivec2 pixel = cell * 2;
	float depth = 0.0;
	for (int index = 0; index < 4; ++index)
	{
		ivec2 at = min(cell * 2 + ivec2(index & 1, index >> 1), last);
		float here = texelFetch(sceneDepth, at, 0).r;
		if (here > 0.0 && (depth == 0.0 || (nearest ? here > depth : here < depth)))
		{
			depth = here;
			pixel = at;
		}
	}
	if (depth <= 0.0)
		return;
	mat3 toRender = transpose(mat3(frame.view));
	vec3 at = SampleAt(pixel, depth, post.more.xy);
	outPlace.w = -at.z;
	vec3 normal = normalize(toRender * (texelFetch(sceneNormals, pixel, 0).xyz * 2.0 - 1.0));

	// The first of the leaning ways is where the surface mirrors, or that way from the normal where it hardly leans: that
	// and the normal's are most of what is read.
	vec3 mirrored = reflect(normalize(toRender * at), normal);
	float leans = clamp(dot(mirrored, normal), 0.0, kProbeWayLeans);
	vec3 along = mirrored - normal * dot(mirrored, normal);
	if (dot(along, along) < kLeastProbeLeaning * kLeastProbeLeaning)
		along = cross(normal, abs(normal.y) < 0.7 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0));
	along = normalize(along);
	vec3 across = cross(normal, along);
	vec3 ways[PROBE_WAYS];
	for (int way = 0; way < PROBE_WAYS; ++way)
		ways[way] = ProbeWay(way, normal, along, across, leans);
	vec3 light[PROBE_WAYS];
	float share = ProbesAlong(toRender * at, normal, ways, light);

	// With the rest that falls there, where the probes' is not all.
	if (share < 1.0)
	{
		Shelter shelter = ShelterAt(toRender * at, true);
		for (int way = 0; way < PROBE_WAYS; ++way)
		{
			vec3 sky = textureLod(environmentIrradiance, ways[way], 0.0).rgb;
			if (shelter.cover > 0.0)
				sky = ShelteredLight(shelter, ways[way], sky);
			light[way] = mix(sky, light[way], share);
		}
	}
	vec4 luminance = vec4(
	    dot(light[0], kProbeLuminance), dot(light[1], kProbeLuminance), dot(light[2], kProbeLuminance),
	    dot(light[3], kProbeLuminance));
	outLight = ProbeLightOf(luminance, normal, along, across, leans);
	outPlace.xyz = vec3(light[0].rb / max(luminance.x, 1.0e-6), share);
}
