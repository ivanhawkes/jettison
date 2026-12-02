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

// The most a meshlet holds that the mesh stage draws: Render::kMeshletMaxVertices and
// kMeshletMaxTriangles. A model cut into larger meshlets draws on the indexed path.
const uint kMeshletMaxVertices = 128u;
const uint kMeshletMaxTriangles = 128u;

// The task stage's meshlets a workgroup, and the mesh stage's invocations a meshlet:
// Render::kMeshletTaskGroup and kMeshletMeshGroup.
const uint kMeshletTaskGroup = 32u;
const uint kMeshletMeshGroup = 32u;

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
// task stage keeps, then the meshlets. Render's kMeshletCountWords.
layout(buffer_reference, std430, buffer_reference_align = 4) buffer MeshletCounts
{
	uint words[];
};

// What a task workgroup hands its mesh workgroups: the instance, by its index in the frame's, and
// the meshlets it keeps, by their index in the model's tables, in order, with the cuts each is in
// (meshlet_cull.glsl's MeshletVisibleCuts).
struct MeshletPayload
{
	uint instance;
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

#endif
