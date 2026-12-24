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
	WriteVertex(
	    0u, instance, localPosition, localNormal, localTangent, inPosition, inNormal, draw.streams,
	    uint(gl_VertexIndex));
#ifdef MOTION
	uint index = uint(gl_InstanceIndex);
	WriteMotion(
	    0u, instance, index, localPosition,
	    instance.skin.y != 0u ? LastPosition(motions[index], uint(gl_VertexIndex), localPosition)
	                          : localPosition);
#endif
}
