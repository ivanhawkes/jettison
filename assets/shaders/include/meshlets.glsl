// A model's meshlets on the device, as Render::PackMeshlets lays them out in its meshlet buffer
// (render/src/vulkan/Model.h), and what the task stage hands the mesh stage. The buffer starts with
// its header, which says where in it, in bytes, the cull table (meshlet_cull.glsl's MeshletCullEntry
// a meshlet), the group table (MeshletGroupEntry a group), the draw table (MeshletDrawEntry a
// meshlet) and the page table (the address of each page's slot in the page pool) start. A slot
// holds its page's stream table (mesh_vertex.glsl), kMeshletPageStreams entries, then its streams
// and its triangles, at the offsets its entries and its meshlets' draw entries give from the table. A program that includes this includes draw.glsl with MESHLETS,
// mesh_vertex.glsl and meshlet_cull.glsl first, and enables GL_EXT_buffer_reference and
// GL_EXT_buffer_reference_uvec2.

#ifndef JETTISON_MESHLETS_GLSL
#define JETTISON_MESHLETS_GLSL

// A page's stream table: the sets' places, then the position, the normal and the tangent.
const uint kMeshletPageStreams = 2u * kVertexSets + 3u;
const uint kMeshletPositionStream = 2u * kVertexSets;
const uint kMeshletNormalStream = 2u * kVertexSets + 1u;
const uint kMeshletTangentStream = 2u * kVertexSets + 2u;

// A meshlet's draw entry: its page, by its index in the page table; its first vertex in the page's
// streams; its triangles' offset from the page's stream table, three local vertex indices a byte
// each; and its vertex count (low 16 bits) and triangle count (high 16 bits).
struct MeshletDrawEntry
{
	uint page;
	uint firstVertex;
	uint triangles;
	uint counts;
};

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer MeshletHeader
{
	uint cullOffset;
	uint groupOffset;
	uint drawOffset;
	uint meshletCount;
	uint pageOffset;
	uint pageCount;
	uint feedbackOffset;
	uint placeOffset;
};

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer MeshletCulls
{
	MeshletCullEntry culls[];
};

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer MeshletGroups
{
	MeshletGroupEntry groups[];
};

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer MeshletDraws
{
	MeshletDrawEntry draws[];
};

// Each page's slot, by its address, low word first.
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer MeshletPages
{
	uvec2 pages[];
};

// Where a tree's part stands in its tree (Render::GpuTreePlace): its place and scale, and its turn, a
// quaternion as four snorm16.
struct TreePlace
{
	vec4 at;
	uvec2 turn;
	uvec2 unused;
};

// How many times the error of another model's cut a tree's parts are cut by: leaves by the thousand hide it, and half
// the triangles go.
const float kTreeCut = 2.0;

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer TreePlaces
{
	TreePlace places[];
};

// The model's feedback, which the streaming reads back (docs/rendering.md, "Streaming meshlets"): a
// word a page, set to the draw's stamp where a meshlet of a group that refines is in the page, so the
// page is in use; then a word a group, set where a meshlet in the cut wants the group it was simplified
// from (MeshletWants). Render::WriteMeshletFeedback is the same on the CPU.
layout(buffer_reference, std430, buffer_reference_align = 4) buffer MeshletFeedback
{
	uint words[];
};

// The meshlet check's bits (Render::CheckKeptMeshlets): a bit for each meshlet of each instance the
// check compares, set for one the task stage keeps, an instance's first bit in its GpuInstance's
// meshlet.z, as bits; kMeshletUnchecked for one it does not compare.
layout(buffer_reference, std430, buffer_reference_align = 4) buffer MeshletKept
{
	uint words[];
};

const uint kMeshletUnchecked = 0xffffffffu;

// The frame's meshlet counts (Render::FrameStats): for each view, the triangles of the meshlets the
// task stage draws, then the meshlets; and last the camera's meshlets it leaves out as hidden. Render's
// kMeshletCountWords.
layout(buffer_reference, std430, buffer_reference_align = 4) buffer MeshletCounts
{
	uint words[];
};

// What a task workgroup hands its mesh workgroups: the instance, by its index in the frame's, its
// place in it for a tree's part, and
// the meshlets it keeps, by their index in the model's tables, in order, with the cuts each is in
// (meshlet_cull.glsl's MeshletVisibleCuts).
struct MeshletPayload
{
	uint instance;
	uint place;
	uint meshlets[kMeshletTaskGroup];
	uint cuts[kMeshletTaskGroup];
};

// An address in the buffer, offset bytes from its start: the device address's low word, carried into
// the high one, since a 64-bit integer is a device feature the engine does not require.
uvec2 MeshletAddress(uint offset)
{
	uint carry;
	uint low = uaddCarry(draw.meshlets.x, offset, carry);
	return uvec2(low, draw.meshlets.y + carry);
}

// The draw's tree's part's place, by its index in the part's.
TreePlace TreePlaceAt(uint place)
{
	MeshletHeader header = MeshletHeader(draw.meshlets);
	return TreePlaces(MeshletAddress(header.placeOffset)).places[place];
}

vec4 TurnOf(TreePlace place)
{
	return normalize(vec4(unpackSnorm2x16(place.turn.x), unpackSnorm2x16(place.turn.y)));
}

vec3 Turned(vec4 turn, vec3 direction)
{
	return direction + 2.0 * cross(turn.xyz, cross(turn.xyz, direction) + turn.w * direction);
}

// How many pixels a metre is at a tree where it begins to sway, and where it sways whole: there the top of one is
// carried some three of them.
const float kTreeSwaysFrom = 15.0;
const float kTreeSwaysWhole = 30.0;

// The wind at the tree the transform puts in render space.
TreeWind WindAtTree(mat4 model, Wind wind)
{
	float pixels = abs(frame.projection[1][1]) * frame.clusterTile.w * 0.5 / max(length(model[3].xyz), 0.01);

	// Its turn about its trunk sets it apart from its neighbours.
	float own = 3.1 * model[0].x + 2.3 * model[0].z;
	return TreeWindAt(model[3].xz, own, smoothstep(kTreeSwaysFrom, kTreeSwaysWhole, pixels), wind);
}

// A way or a distance in render space along the axes of a transform of one scale, and in its metres.
vec3 WithinTree(mat4 model, vec3 carried)
{
	return carried * mat3(model) / dot(model[0].xyz, model[0].xyz);
}

// How far the wind carries a place in the tree, which is in a part whose root is there, both in the tree's space, as
// the result is. What stands in it many times is a branch, with leaves.
vec3 CarriedInTree(mat4 model, vec3 place, vec3 root, TreeWind tree)
{
	mat3 axes = mat3(model);
	vec3 carried = TreeCarried(axes * place, tree);
	if (draw.places > 1u)
		carried += LeafFlutter(axes * (place - root), dot(root, vec3(2.1, 3.7, 2.9)), tree);
	return WithinTree(model, carried);
}

#endif
