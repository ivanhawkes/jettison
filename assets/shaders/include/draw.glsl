// A scene draw's push constants, read by the vertex and fragment stages: Render's DrawPushConstants
// (render/src/vulkan/Renderer.cpp), whose size is asserted there. What differs between the instances
// of one draw is in the instance buffer (mesh_vertex.glsl), not here.

layout(push_constant) uniform Draw
{
	// Where the draw's material parameters start in the frame's material buffer.
	uint materialOffset;
	// The cascade a shadow-depth draw renders into (shadow_depth.vert); other draws ignore it.
	uint shadowCascade;
	// The device address of the draw's model's stream table (mesh_vertex.glsl), low word first; a
	// draw that fetches no set ignores it.
	uvec2 streams;
#ifdef WATER
	// Water's alone: its mesh's least and most x and z, and its top, in object space. Render's WaterPushConstants.
	vec4 sheet;
	float sheetTop;
#endif
#ifdef MESHLETS
	// A meshlet draw's (meshlets.glsl), which the task and mesh stages read and the fragment stage
	// does not declare: the address of the model's meshlets, the draw's primitive's run of them, the
	// draw's first instance in the frame's instances, a workgroup's row of the dispatch each, and the
	// view it is culled against (frame.glsl's meshletViews); and the meshlet check's bits, which the
	// task stage sets for each meshlet it keeps (meshlets.glsl's MeshletKept), 0 when it is off; and
	// the frame's meshlet counts, which it adds what it keeps to (MeshletCounts), 0 for a draw not
	// counted; and the stamp the task stage writes to the model's feedback (MeshletFeedback); and which
	// of the meshlets the view keeps it draws, by what hides them (depth_pyramid.glsl's kOcclusionOff
	// and the rest); and for a tree's part, how many times it stands in a tree, 0 for any other model, and
	// the draw's first of those rows, a place of an instance each (meshlets.glsl's TreePlace). Render's
	// MeshletPushConstants.
	uvec2 meshlets;
	uint firstMeshlet;
	uint meshletCount;
	uint firstInstance;
	uint view;
	uvec2 kept;
	uvec2 counts;
	uint stamp;
	uint occlusion;
	uint places;
	uint firstRow;
#endif
} draw;
