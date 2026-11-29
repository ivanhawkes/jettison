#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require

#include "draw.glsl"
#include "frame.glsl"
#include "material_block.glsl"
#include "mesh_vertex.glsl"

// Built as shadow_depth.vert with SHADOW_DEPTH, the sun's shadow pass: the same position, skinned
// the same way, into the cascade the draw names, with no fragment stage. Built as depth_prepass.vert
// with DEPTH_PREPASS, the opaque depth prepass: the same position into the view, and for its fragment
// stage (depth_prepass.frag) the view-space normal and the object's ID.
#if defined(SHADOW_DEPTH) || defined(DEPTH_PREPASS)
#define DEPTH_ONLY
#endif

// The prepass's depths are what the opaque pass tests its own against for equality, so every variant
// has to compute the position the same way, whatever else it computes.
invariant gl_Position;

// Built as planet.vert with PLANET, for planet.frag, which works out its texture coordinates and
// normal from the direction out of the body's centre, and so takes neither these nor the vertex
// normal. The colour is the material's colour set's, white for none; the texture coordinate sets are
// the ones the material's slots read, fetched from the model's streams, two to a vec4 and zeros for
// the rest (mesh_tex_coords.glsl).
#if !defined(DEPTH_ONLY) && !defined(PLANET)
#define PULLS_SETS
layout(location = 0) out vec3 fragColor;
layout(location = 10) out vec4 fragTexCoordSets[4];
#endif
#if !defined(UNLIT) && !defined(DEPTH_ONLY)
// Built as unlit.vert with UNLIT, for a program that is not lit and so takes neither.
#ifndef PLANET
layout(location = 2) out vec3 fragNormal;
#endif
layout(location = 3) out vec3 fragRenderPosition;
#endif
#ifdef TRIPLANAR
// Triplanar mapping projects along the object's own axes, in the bind pose before skinning, so the
// texture stays on the surface as the object moves and turns. The position is in metres along
// those axes - object space times the transform's scale - so a box stretched to a 60-metre hull
// takes its plating at one size on every face, and the repeat rate is per metre.
layout(location = 4) out vec3 fragObjectPosition;
layout(location = 5) out vec3 fragObjectNormal;
#endif
#ifdef DEPTH_PREPASS
layout(location = 0) out vec3 fragViewNormal;
layout(location = 1) flat out uint fragObject;
#endif
#ifdef PLANET
// The direction out of the body's centre in its own axes, +Y its spin axis, and the rotation from
// those axes to render space for the tangent frame built from it. A body is scaled evenly, so its
// rotation is the model matrix's columns at unit length.
layout(location = 4) out vec3 fragBodyDirection;
layout(location = 5) flat out mat3 fragBodyToRender;
// One more than the body's index in the frame's body list (frame.glsl), 0 for a body with neither
// air nor rings.
layout(location = 8) flat out uint fragBody;
#endif
#ifndef DEPTH_ONLY
// The instance's scale on its material's glow, which every program drawn with this stage takes at
// this location and multiplies its emissive parameter by.
layout(location = 9) flat out vec4 fragEmissiveScale;
#endif

void main()
{
	Instance instance = instances[gl_InstanceIndex];
	vec4 localPosition = vec4(inPosition, 1.0);
	vec3 localNormal = inNormal;
	if (instance.skin.y != 0u)
	{
		uint base = instance.skin.x;
		mat4 skinMatrix = inWeights.x * jointMatrices[base + inJoints.x] +
		                  inWeights.y * jointMatrices[base + inJoints.y] +
		                  inWeights.z * jointMatrices[base + inJoints.z] +
		                  inWeights.w * jointMatrices[base + inJoints.w] +
		                  inWeights1.x * jointMatrices[base + inJoints1.x] +
		                  inWeights1.y * jointMatrices[base + inJoints1.y] +
		                  inWeights1.z * jointMatrices[base + inJoints1.z] +
		                  inWeights1.w * jointMatrices[base + inJoints1.w];
		localPosition = skinMatrix * localPosition;
		localNormal = mat3(skinMatrix) * localNormal;
	}
	vec4 renderPosition = instance.model * localPosition;
#ifdef SHADOW_DEPTH
	gl_Position = frame.shadowMatrices[draw.shadowCascade] * renderPosition;
#else
	gl_Position = frame.projection * frame.view * renderPosition;
#endif
#ifdef PULLS_SETS
	uvec4 sets = MaterialSets();
	uint vertex = uint(gl_VertexIndex);
	fragColor = sets.w == 0u ? vec3(1.0) : FetchColor(sets.w - 1u, vertex).rgb;
	vec4 texCoordSets[4] = vec4[4](vec4(0.0), vec4(0.0), vec4(0.0), vec4(0.0));
	for (uint set = 0u; set < kVertexSets; ++set)
	{
		if ((sets.z & (1u << set)) == 0u)
			continue;
		vec2 texCoord = FetchTexCoord(set, vertex);
		if (set % 2u == 0u)
			texCoordSets[set / 2u].xy = texCoord;
		else
			texCoordSets[set / 2u].zw = texCoord;
	}
	fragTexCoordSets = texCoordSets;
#endif
#if !defined(UNLIT) && !defined(DEPTH_ONLY)
#ifndef PLANET
	fragNormal = normalize(mat3(transpose(inverse(instance.model))) * localNormal);
#endif
	fragRenderPosition = renderPosition.xyz;
#endif
#ifndef DEPTH_ONLY
	fragEmissiveScale = instance.emissiveScale;
#endif
#ifdef DEPTH_PREPASS
	fragViewNormal = mat3(frame.view) * (mat3(transpose(inverse(instance.model))) * localNormal);
	fragObject = instance.skin.w;
#endif
#ifdef TRIPLANAR
	vec3 scale = vec3(
	    length(instance.model[0].xyz), length(instance.model[1].xyz), length(instance.model[2].xyz));
	fragObjectPosition = inPosition * scale;
	fragObjectNormal = inNormal;
#endif
#ifdef PLANET
	fragBodyDirection = inPosition;
	fragBodyToRender = mat3(
	    normalize(instance.model[0].xyz), normalize(instance.model[1].xyz),
	    normalize(instance.model[2].xyz));
	fragBody = instance.skin.z;
#endif
}
