#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_ray_query : require

// The debug view of what rays are traced against (Render::DebugView::Rays): the nearest surface along
// each pixel's ray, its material's base colour lit from the camera by its normal, all of it fetched
// through the hit and none from the raster.

#include "frame.glsl"
#include "vertex_streams.glsl"
#include "rays.glsl"
#include "view.glsl"

// The hit's material, as material_block.glsl reads a draw's.
struct HitMaterial
{
	uint materialOffset;
};
HitMaterial draw;

#include "alpha_test.glsl"
#include "material.glsl"

layout(location = 0) in vec2 fragUv;
layout(location = 0) out vec4 outColor;

const vec3 kMissColor = vec3(0.01, 0.02, 0.05);

// The light a surface seen edge on has, of what one seen square on does.
const float kEdgeLight = 0.2;

void main()
{
	vec2 scale = vec2(frame.projection[0][0], frame.projection[1][1]);
	vec3 view = ViewPointAtDepth(gl_FragCoord.xy, frame.clusterTile.zw, scale, 1.0);
	vec3 direction = transpose(mat3(frame.view)) * view;

	// The direction is a view depth of one long, so the distances are view depths.
	RayHit hit;
	if (!TraceNearest(
	        vec3(0.0), direction, frame.clusterDepth.x, kFarthestRay,
	        gl_RayFlagsCullBackFacingTrianglesEXT, hit))
	{
		outColor = vec4(kMissColor, 1.0);
		return;
	}
	RayInstance instance = rayInstances[hit.draw];
	uvec3 vertices = HitVertices(instance, hit);
	draw.materialOffset = rayGeometries[instance.firstGeometry + hit.geometry].materialOffset;

	// As mesh.frag has it: the default program's place for the base colour, which a hit of another
	// program's material is taken to have too.
	vec4 base = MaterialParameter(kAlphaTestBaseColor);
	uint set = MaterialSlotSet(kAlphaTestBaseColorTexture);
	vec2 uv = set == kMaterialNoSet ? vec2(0.0) : HitTexCoord(instance, hit, vertices, set);
	base *= textureLod(
	    sampler2D(
	        materialTextures[nonuniformEXT(MaterialTextureIndex(kAlphaTestBaseColorTexture))],
	        materialSampler),
	    uv, 0.0);
	uint colorSet = MaterialSets().y;
	if (colorSet != 0u)
		base *= HitColor(instance, hit, vertices, colorSet - 1u);
	float facing = abs(dot(HitNormal(instance, hit, vertices), normalize(direction)));
	outColor = vec4(base.rgb * mix(kEdgeLight, 1.0, facing), 1.0);
}
