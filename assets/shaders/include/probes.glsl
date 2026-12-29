// The frame's probe volumes (Render::ProbeField) and the light a place has by them, for light_reach.glsl's one way in, whose
// arithmetic is probe.glsl's. Needs frame.glsl.

#ifndef JETTISON_PROBES_GLSL
#define JETTISON_PROBES_GLSL

#include "light_list.glsl"
#include "probe.glsl"

// Render::GpuProbeVolume: a box of probes, by render space.
struct ProbeVolume
{
	// xyz: each of the box's axes, unit length, w: how far along it render space's origin is from its middle.
	vec4 toBox[3];
	// xyz: half its sides, in metres, w: how far outside it the last of its light is.
	vec4 halfSides;
	// xyz: the step between its probes, w: the least of the three.
	vec4 steps;
	// xyz: how many probes along each, w: the first of them in the atlases.
	uvec4 grid;
};

layout(std430, set = 0, binding = 41) readonly buffer ProbeVolumes
{
	ProbeVolume probeVolumes[];
};

// By a layer for each of what is shown and what is being filled: the light that arrives over pi, in whites, on a surface
// that faces each way; and the mean and the mean square of how far off what a probe meets each way is, in metres, 0 for a
// probe that is not read, with the probe's shift (ProbeShift) in every texel of its tile.
layout(set = 0, binding = 39) uniform sampler2DArray probeLight;
layout(set = 0, binding = 40) uniform sampler2DArray probeDistances;

// The volumes that are read, x: the first in the list and y: how many, and z: the layer; the filling sets its own.
uvec3 probesRead = uvec3(0u, frame.probes.x, frame.probes.y);

// The light by probes at a place: the share of all its light that is theirs, and theirs over pi on a surface that faces each
// of the two ways asked for, in whites.
struct ProbesAbout
{
	float share;
	vec3 facing;
	vec3 mirrored;
};

vec3 ToProbeBox(ProbeVolume volume, vec3 way)
{
	return vec3(dot(volume.toBox[0].xyz, way), dot(volume.toBox[1].xyz, way), dot(volume.toBox[2].xyz, way));
}

vec3 PlaceInProbeBox(ProbeVolume volume, vec3 at)
{
	return ToProbeBox(volume, at) + vec3(volume.toBox[0].w, volume.toBox[1].w, volume.toBox[2].w);
}

// Where in a probe's tile a way is, in texels.
vec2 ProbeInTile(vec3 way, int side)
{
	return float(kProbeEdge) + (ProbeFold(way) * 0.5 + 0.5) * float(side);
}

// The ways ProbesAlong is asked for at once.
#ifndef PROBE_WAYS
#define PROBE_WAYS 2
#endif

// Of a surface at a place in render space with a normal, or of a place alone, whose normal is 0: the share of its light that
// is by probes, and that over pi on what faces each of the ways. The
// two volumes it is deepest in are read, which are one but near where they meet, each by what each of the eight probes about
// the place counts there.
// shortcut: every place asks every volume listed, 32 at the most, to be put in the cluster grid when a frame has many.
float ProbesAlong(vec3 at, vec3 normal, vec3 ways[PROBE_WAYS], out vec3 light[PROBE_WAYS])
{
	for (int way = 0; way < PROBE_WAYS; ++way)
		light[way] = vec3(0.0);
	if ((kFitsLights & kFitsProbes) == 0u)
		return 0.0;
	at += frame.toShared.xyz;
	uvec2 found = uvec2(0u);
	vec2 inward = vec2(-1.0e9);
	for (uint index = probesRead.x; index < probesRead.x + probesRead.y; ++index)
	{
		vec3 place = at + normal * (kProbeLift * probeVolumes[index].steps.w);
		float into = ProbeInward(PlaceInProbeBox(probeVolumes[index], place), probeVolumes[index].halfSides.xyz);
		if (into <= -probeVolumes[index].halfSides.w || into <= inward.y)
			continue;
		bool deepest = into > inward.x;
		found = deepest ? uvec2(index, found.x) : uvec2(found.x, index);
		inward = deepest ? vec2(into, inward.x) : vec2(inward.x, into);
	}
	if (inward.x <= -1.0e9)
		return 0.0;
	float margin = probeVolumes[found.x].halfSides.w;
	float covered = clamp(1.0 + inward.x / max(margin, 1.0e-4), 0.0, 1.0);
	float share = ProbeFirstShare(inward.x, inward.y, margin);
	vec2 distancesOver = 1.0 / vec2(textureSize(probeDistances, 0).xy);
	vec2 lightOver = 1.0 / vec2(textureSize(probeLight, 0).xy);
	float layer = float(probesRead.z);
	float whole = 0.0;
	for (uint turn = 0u; turn < 2u && share > 0.0; ++turn, share = 1.0 - share)
	{
		ProbeVolume volume = probeVolumes[found[turn]];
		vec3 outward = ToProbeBox(volume, normal);
		vec3 place = PlaceInProbeBox(volume, at) + outward * (kProbeLift * volume.steps.w);
		vec3 along = clamp(
		    (place + volume.halfSides.xyz) / volume.steps.xyz - 0.5, vec3(0.0), vec3(volume.grid.xyz - 1u));
		uvec3 low = uvec3(along);
		vec3 past = along - vec3(low);
		vec2 wayAt[PROBE_WAYS];
		for (int way = 0; way < PROBE_WAYS; ++way)
			wayAt[way] = ProbeInTile(ToProbeBox(volume, ways[way]), kProbeLightSide);
		for (uint corner = 0u; corner < 8u; ++corner)
		{
			uvec3 high = uvec3(corner & 1u, (corner >> 1u) & 1u, corner >> 2u);
			vec3 shares = mix(1.0 - past, past, vec3(high));
			float counts = shares.x * shares.y * shares.z * share;
			if (counts <= 0.0)
				continue;
			uvec3 cell = low + high;
			uint probe = volume.grid.w + (cell.z * volume.grid.y + cell.y) * volume.grid.x + cell.x;
			ivec2 own = ProbeTile(probe, kProbeDistanceSide);
			vec3 shift = ProbeShift(texelFetch(probeDistances, ivec3(own, probesRead.z), 0).ba);
			vec3 from = place + volume.halfSides.xyz - (vec3(cell) + 0.5 + shift) * volume.steps.xyz;
			float away = max(length(from), 1.0e-4);
			from /= away;
			vec2 texel = vec2(own) + ProbeInTile(from, kProbeDistanceSide);
			vec2 moments = textureLod(probeDistances, vec3(texel * distancesOver, layer), 0.0).rg;
			counts *= ProbeCounts(-dot(from, outward), ProbeSees(moments, away));
			vec2 tile = vec2(ProbeTile(probe, kProbeLightSide));
			for (int way = 0; way < PROBE_WAYS; ++way)
				light[way] += textureLod(probeLight, vec3((tile + wayAt[way]) * lightOver, layer), 0.0).rgb * counts;
			whole += counts;
		}
	}
	for (int way = 0; way < PROBE_WAYS; ++way)
		light[way] /= max(whole, 1.0e-20);
	return covered;
}

#if PROBE_WAYS == 2
ProbesAbout ProbesAt(vec3 at, vec3 normal, vec3 facing, vec3 mirrored)
{
	vec3 light[2];
	float share = ProbesAlong(at, normal, vec3[2](facing, mirrored), light);
	return ProbesAbout(share, light[0], light[1]);
}
#endif

#endif
