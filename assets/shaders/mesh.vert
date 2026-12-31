#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require

#include "draw.glsl"
#include "frame.glsl"
#include "material_block.glsl"
#include "mesh_vertex.glsl"
#ifdef MOTION
#define MOTION_VERTICES
#include "motion.glsl"
#endif
#ifdef DEPTH_PREPASS
#include "prepass_instance.glsl"
#endif

#ifdef WATER
#include "water.glsl"

// The swell's place in water.program.yaml.
const uint kSwell = 6u;

// Whether it has one, as water.frag's.
layout(constant_id = 0) const uint kVariants = 0u;

// Where a vertex of the swell's rings (docs/rendering.md, "Water") is in object space, now and in the last frame: on the
// water, inside its mesh's bounds, at the swell's height; and how steep that is, and how far apart they are. The corner is
// by the ring's cells, y the ring.
void SwellPositions(Instance instance, vec3 corner, out vec3 now, out vec3 last, out vec3 steep)
{
	vec4 swell = MaterialParameter(kSwell);
	mat3 axes = mat3(instance.model);
	vec3 place = SwellPlace(corner.xz, uint(corner.y), -instance.model[3].xz, SwellLongest(swell));
	vec3 on = inverse(axes) * vec3(place.x, 0.0, place.y);
	on = vec3(clamp(on.xz, draw.sheet.xy, draw.sheet.zw), draw.sheetTop).xzy;
	vec3 scale = vec3(length(axes[0]), length(axes[1]), length(axes[2]));
	vec2 room = min(on.xz - draw.sheet.xy, draw.sheet.zw - on.xz) * scale.xz;
	float whole = smoothstep(0.0, kSwellEdge, min(room.x, room.y));
	vec2 onWater = (axes * on).xz;
	vec3 swells = whole * SwellAt(onWater, place.z, swell, frame.wind.way.w);
	now = on + vec3(0.0, swells.x / scale.y, 0.0);
	steep = vec3(swells.yz, place.z);
#ifdef MOTION
	last = on + vec3(0.0, whole * SwellAt(onWater, place.z, swell, frame.lastWind.way.w).x / scale.y, 0.0);
#else
	last = now;
#endif
}
#endif

// Its outputs and variants (SHADOW_DEPTH, DEPTH_PREPASS, MOTION, PLANET, UNLIT, TRIPLANAR) are the mesh
// stage's too, in mesh_stage.glsl.
#include "mesh_stage.glsl"

void main()
{
	Instance instance = instances[gl_InstanceIndex];
	vec3 localPosition = inPosition;
	vec3 localNormal = inNormal;
	vec4 localTangent = inTangent;
	if (instance.skin.y != 0u)
	{
		localPosition = DeformedPosition(instance, uint(gl_VertexIndex));
		localNormal = DeformedNormal(instance, uint(gl_VertexIndex));
		localTangent = DeformedTangent(instance, uint(gl_VertexIndex));
	}
	vec3 restPosition = inPosition;
#ifdef WATER
	vec3 lastPosition = inPosition;
	vec3 steep = vec3(0.0);
	if (kVariants != 0u)
	{
		SwellPositions(instance, inPosition, localPosition, lastPosition, steep);
		restPosition = vec3(localPosition.x, draw.sheetTop, localPosition.z);
	}
#ifndef DEPTH_PREPASS
	fragSwell = steep;
	for (uint four = 0u; four < kSwellFours; ++four)
		fragSwellRounds[four] =
		    kVariants != 0u ? SwellRound(four, MaterialParameter(kSwell), frame.wind.way.w) : vec4(0.0);
#endif
#endif
	WriteVertex(
	    0u, instance, localPosition, localNormal, localTangent, restPosition, inNormal, draw.streams,
	    uint(gl_VertexIndex));
	uint index = uint(gl_InstanceIndex);
#ifdef MOTION
	fragInstance = PackPrepassInstance(index, instance, 0u, motions[index].frames);
#elif defined(DEPTH_PREPASS)
	fragInstance = PackPrepassInstance(index, instance, 0u, 0.0);
#endif
#if defined(MOTION) && defined(WATER)
	WriteMotion(0u, instance, index, localPosition, lastPosition);
#elif defined(MOTION)
	WriteMotion(
	    0u, instance, index, localPosition,
	    instance.skin.y != 0u ? LastPosition(motions[index], uint(gl_VertexIndex), localPosition)
	                          : localPosition);
#endif
}
