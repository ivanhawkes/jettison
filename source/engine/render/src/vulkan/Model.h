#pragma once

#include <vulkan/vulkan.h>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/geometry/GltfFile.h>
#include <jettison/geometry/Meshlets.h>
#include <jettison/geometry/Opacity.h>
#include <jettison/render/Canopy.h>
#include <jettison/render/Mesh.h>
#include <jettison/render/MeshletCull.h>
#include <jettison/render/MeshletResidency.h>
#include <jettison/render/Texture.h>
#include <jettison/vfs/FileSystem.h>

#include "vulkan/DeviceContext.h"

namespace Jettison::Vfs
{
class FileSystem;
}

namespace Jettison::Render
{
class MeshletStreamer;
}

namespace Jettison::Render
{
// How the mesh programs' vertex input reads a Vertex: one binding, every attribute in it.
VkVertexInputBindingDescription VertexBindingDescription();

std::vector<VkVertexInputAttributeDescription> VertexAttributeDescriptions();

// A set of a model's on the CPU, until Upload packs it: components values a vertex, as floats (a
// normalised value as fastgltf reads it), stored as Type, and for a texture coordinate set the
// offset (xy) and scale (zw) that take a value back to the set's own (Geometry::TexCoordSet).
struct VertexSetStream
{
	enum class Type : std::uint32_t
	{
		Float,
		Unorm16,

		// Only a meshlet page's normals are (PackMeshlets).
		Snorm16,
	};

	std::uint32_t components{};
	Type type{Type::Float};
	glm::vec4 dequant{0.0f, 0.0f, 1.0f, 1.0f};
	std::vector<float> values;
};

// A set as the device reads it, an entry of the model's stream table (assets/shaders/include/
// mesh_vertex.glsl's VertexStream): its values at offset bytes from the table, a vertex every stride
// bytes, as VertexSetStream has them.
struct GpuVertexStream
{
	std::uint32_t offset{};
	std::uint32_t stride{};
	std::uint32_t components{};
	VertexSetStream::Type type{VertexSetStream::Type::Float};
	glm::vec4 dequant{0.0f, 0.0f, 1.0f, 1.0f};
};
static_assert(sizeof(GpuVertexStream) == 32);
static_assert(offsetof(GpuVertexStream, stride) == 4);
static_assert(offsetof(GpuVertexStream, components) == 8);
static_assert(offsetof(GpuVertexStream, type) == 12);
static_assert(offsetof(GpuVertexStream, dequant) == 16);

// The stream table's entries: the texture coordinate sets, then the colour sets, one place each for as
// many as a mesh may have, unused ones zero.
inline constexpr std::size_t kStreamTableEntries = 2 * Geometry::kMaxVertexSets;

// The alignment mesh_vertex.glsl's VertexStreams declares (buffer_reference_align), which the stream
// buffer's start is allocated at and every stream's offset in it is rounded up to.
inline constexpr VkDeviceSize kStreamTableAlignment = 16;

// Whether a stream table's device address is one the shader may read it at.
constexpr bool IsStreamTableAligned(VkDeviceAddress address)
{
	return address % kStreamTableAlignment == 0;
}

// A primitive of a model's finest level's run of its meshlets, in the model's meshlet tables; none
// for a model drawn on the indexed path.
struct MeshletRange
{
	std::uint32_t firstMeshlet{};
	std::uint32_t meshletCount{};
};

// Where a model's meshlet pages are read from as the view wants them (MeshletStreamer), on the I/O
// worker: its page file, the very file its head was read from (info, so a page file a cook has
// replaced since is refused rather than read against the old head), whose page data starts dataOffset
// bytes in; the file's head, shared by every mesh of the model file; and for each of the model's
// pages, its page in the file, its slot's bytes before its data (its stream table and the colour a
// set it lacks reads), and the bytes of its data its meshlets read.
struct MeshletPageSource
{
	std::string path;
	Vfs::FileInfo info;
	std::uint64_t dataOffset{0};
	std::shared_ptr<const Geometry::MeshletFile> pFile;
	std::vector<std::uint32_t> filePages;
	std::vector<std::vector<std::byte>> heads;
	std::vector<std::size_t> dataBytes;
};

// A model's meshlets, as PackMeshlets lays them out for the meshlet stages, before Upload makes
// its buffer and places its pages in the pool: the buffer's bytes, its page table zero until then;
// each page as its slot holds it where it was decoded with the model, and empty where it was not;
// the pages' map, whose tables are the cull and group tables the buffer holds, for the meshlet check
// to cull them with on the CPU (CheckKeptMeshlets); where the rest are read from; and each primitive
// of its finest level's run of them.
struct MeshletGeometry
{
	std::vector<std::byte> bytes;
	std::vector<std::vector<std::byte>> pages;
	MeshletPageMap map;
	std::shared_ptr<const MeshletPageSource> source;
	std::vector<MeshletRange> primitives;
};


// A page's stream table: the sets' places, then its position, normal and tangent (meshlets.glsl).
inline constexpr std::size_t kMeshletPositionStream = kStreamTableEntries;
inline constexpr std::size_t kMeshletNormalStream = kStreamTableEntries + 1;
inline constexpr std::size_t kMeshletTangentStream = kStreamTableEntries + 2;
inline constexpr std::size_t kMeshletPageStreams = kStreamTableEntries + 3;

// The meshlet buffer's header, as meshlets.glsl's MeshletHeader: where its cull, group, draw and
// page tables and its feedback start, in bytes from its start, its meshlets and its pages.
struct GpuMeshletHeader
{
	std::uint32_t cullOffset{};
	std::uint32_t groupOffset{};
	std::uint32_t drawOffset{};
	std::uint32_t meshletCount{};
	std::uint32_t pageOffset{};
	std::uint32_t pageCount{};
	std::uint32_t feedbackOffset{};

	// Where a tree's part's places start (GpuTreePlace), 0 for any other model.
	std::uint32_t placeOffset{};
};
static_assert(sizeof(GpuMeshletHeader) == 32);
static_assert(offsetof(GpuMeshletHeader, cullOffset) == 0);
static_assert(offsetof(GpuMeshletHeader, groupOffset) == 4);
static_assert(offsetof(GpuMeshletHeader, drawOffset) == 8);
static_assert(offsetof(GpuMeshletHeader, meshletCount) == 12);
static_assert(offsetof(GpuMeshletHeader, pageOffset) == 16);
static_assert(offsetof(GpuMeshletHeader, pageCount) == 20);
static_assert(offsetof(GpuMeshletHeader, feedbackOffset) == 24);
static_assert(offsetof(GpuMeshletHeader, placeOffset) == 28);

// Where a tree's part stands in the tree (Geometry::TreePlace), as meshlets.glsl's TreePlace: its turn
// a quaternion as four snorm16.
struct GpuTreePlace
{
	glm::vec3 at{0.0f};
	float scale{1.0f};
	glm::uvec2 turn{0u};
	glm::uvec2 unused{0u};
};
static_assert(sizeof(GpuTreePlace) == 32);
static_assert(offsetof(GpuTreePlace, scale) == 12);
static_assert(offsetof(GpuTreePlace, turn) == 16);

// A meshlet's draw entry, as MeshletDrawEntry: its page, by its index in the page table; its first
// vertex in the page; its triangles, from the page's stream table; its vertices (low 16 bits) and
// triangles.
struct GpuMeshletDraw
{
	std::uint32_t page{};
	std::uint32_t firstVertex{};
	std::uint32_t triangles{};
	std::uint32_t counts{};
};
static_assert(sizeof(GpuMeshletDraw) == 16);
static_assert(offsetof(GpuMeshletDraw, page) == 0);
static_assert(offsetof(GpuMeshletDraw, firstVertex) == 4);
static_assert(offsetof(GpuMeshletDraw, triangles) == 8);
static_assert(offsetof(GpuMeshletDraw, counts) == 12);

// A page table's entry: the address of the page's slot in the pool (meshlets.glsl's MeshletPages).
using GpuMeshletPage = VkDeviceAddress;

// What a page's slot holds at most (MeshletPagePool): its stream table, the colour a set it lacks
// reads (a float4), and the most a page decodes to.
inline constexpr std::size_t kMeshletSlotBytes =
    (kMeshletPageStreams * sizeof(GpuVertexStream)) + (4 * sizeof(float)) + Geometry::kMeshletPageBytes;
static_assert(kMeshletSlotBytes % kStreamTableAlignment == 0);

// One morph target's deltas at one vertex, as the deform pass reads them (assets/shaders/deform.comp's
// kDelta* offsets, which the asserts below hold to this): the target, by its place in the mesh's (on
// the device, laid out by target, the vertex), and what it adds at a weight of 1 to the vertex's
// position, normal and tangent.
struct MorphDelta
{
	std::uint32_t target{};
	glm::vec3 position{0.0f};
	glm::vec3 normal{0.0f};
	glm::vec3 tangent{0.0f};
};
static_assert(sizeof(MorphDelta) == 40);
static_assert(offsetof(MorphDelta, position) == 4);
static_assert(offsetof(MorphDelta, normal) == 16);
static_assert(offsetof(MorphDelta, tangent) == 28);

// A model's morph targets by vertex (docs/characters.md, "Blend shapes"): the deltas of vertex v are
// deltas[first[v]] up to deltas[first[v + 1]], in target order, a vertex no target moves having none.
// Its stream buffer holds them after its sets by target instead (PackMorph in Model.cpp), so the deform
// pass reads only the deltas of the shapes a draw weighs.
struct MorphTargets
{
	std::uint32_t targets{0};
	std::vector<std::uint32_t> first;
	std::vector<MorphDelta> deltas;
};

struct ModelPrimitive
{
	uint32_t firstIndex{};
	uint32_t indexCount{};

	// The primitive's own base colour image, encoded as the file had it, until the model cache decodes
	// it as the model loads: a KTX 2 file where its texture names one through KHR_texture_basisu, as a
	// cooked file's does.
	std::vector<std::byte> baseColorImageData;
	bool baseColorKtx2{false};

	// The image decoded on the I/O worker as the model loads, which the material cache uploads with
	// the model and then frees (MaterialCache::PlaceBaseColors); no levels for none, or for one that
	// was refused, which draws white.
	TextureData baseColor{};

	// The texture coordinate set its base colour texture reads, by index, as glTF names it.
	std::size_t baseColorTexCoord{0};

	// How many of that set's texture coordinates a unit of its surface spans, over all of it at rest:
	// the root of the one's area over the other's. What a ray picks its texture's level by (rays.glsl).
	float texCoordDensity{0.0f};

	// How many square units its triangles are together, at rest.
	float surface{0.0f};

	// The library material its glTF material binds, by virtual path, as a cooked file's material
	// extras name it (Geometry::GltfFile::LibraryMaterial): drawn in place of the base colour image,
	// which it then has none of. Empty for a primitive that binds none.
	std::string material{};

	// The image decoded, sRGB as glTF says a base colour is, unless a KTX 2 file says otherwise.
	TextureData DecodeBaseColor(TranscodeTarget target, std::string_view name) const;
};

// Geometry on the device: one vertex and one index buffer, a primitive per material, the levels of
// detail as runs of primitives, and a stream buffer of its texture coordinate and colour sets, which
// the programs fetch by its device address (docs/rendering.md, "Texture coordinate sets"). Made in two
// steps, so the slow one runs where a resource's decode does: the geometry is read or generated with no
// device (FromGltf on the I/O worker, FromMeshes for a procedural shape), then Upload makes the buffers
// on the main thread and drops the CPU copy. What draws with it owns the buffers' release
// (render/vulkan/ModelCache.h), since a frame in flight may still read them when the model goes.
class Model
{
  public:
	Model() = default;

	// What tells this model from every other the process makes, as its address does not once it is
	// gone and another is made there: a number counted from 1, 0 for none.
	const std::uint64_t m_serial{NextSerial()};

	Model(const Model &) = delete;

	Model &operator=(const Model &) = delete;

	static std::uint64_t NextSerial()
	{
		static std::atomic<std::uint64_t> s_next{1};
		return s_next.fetch_add(1, std::memory_order_relaxed);
	}

	// The geometry of one of a parsed glTF file's meshes, by its index: its triangle primitives, each
	// with the library material its material binds, or else the base colour image its material names,
	// embedded, since the file's bytes are all there is, and its levels of detail as the file has them
	// (one, exact, for a file that was not cooked). skinJoints is the fewest joints of the skins of the
	// nodes that draw it, which its vertices' joints must be within, and 0 when one of them has no
	// skin, which refuses a vertex with joints. Throws naming the file.
	static std::unique_ptr<Model> FromGltf(
	    const Geometry::GltfFile &file, std::size_t meshIndex, std::size_t skinJoints,
	    std::string_view name);

	// A model from geometry made in code: a primitive per level of detail, finest first, untextured,
	// with a texture coordinate a vertex as its unique set and one colour as its base set. Each level's
	// indices are into its own vertices.
	struct MeshLevel
	{
		std::vector<Vertex> vertices;
		std::vector<glm::vec2> texCoords;
		std::vector<uint32_t> indices;
		float error{};
	};

	static std::unique_ptr<Model> FromMeshes(
	    std::vector<MeshLevel> levels, const glm::vec3 &color, std::string_view name);

	// Makes the buffers, with its coarsest level alone (LoadLevels), named for the validation layer,
	// hands the meshlets' pages to the streamer, which places the pinned ones in the pool and reads the
	// rest as the view wants them, and frees the CPU copy of the meshlets, and of the vertices and sets
	// of a model of one level; one of more keeps them for its finer levels. Throws for sets past what
	// the stream table's offsets reach. The vertex buffer has a device address, which the deform pass
	// reads a skinned model's vertices through. A model whose meshlet buffer the device cannot hold, or
	// whose pinned pages the whole pool could not hold, or given no streamer, draws on the indexed
	// path. One whose pinned pages the pool has no room for now keeps its meshlets, waiting
	// (MeshletsWaiting), and draws indexed until PlaceMeshlets places them.
	void Upload(
	    DeviceContext &deviceContext, const std::string &name, MeshletStreamer *pStreamer = nullptr);

	// Places the meshlets Upload kept waiting, as Upload would have: true once they are placed or have
	// failed (logged, the model drawing indexed), the CPU copy freed; false while the pool still has no
	// room for its pinned pages, which a model retired from it frees (docs/rendering.md, "Streaming
	// meshlets").
	bool PlaceMeshlets(DeviceContext &deviceContext, MeshletStreamer *pStreamer);

	bool MeshletsWaiting() const
	{
		return m_meshletsWaiting;
	}

	// Its meshlets, for Upload to make the meshlet buffer of: a model with them draws by meshlets
	// where the device and the draw can (docs/rendering.md, "Culling meshlets").
	void SetMeshlets(MeshletGeometry geometry);

	// Whether every primitive of its finest level has meshlets to draw by, placed on the device.
	bool HasMeshlets() const
	{
		return !m_meshletRanges.empty() && !m_meshletsWaiting;
	}

	// How many of its levels of detail, coarsest first, its buffers hold (docs/rendering.md, "The
	// geometry budget"): Upload makes them with the coarsest alone, LoadLevels with more or fewer. The
	// finest of them is the finest a draw is given.
	std::uint32_t LevelsLoaded() const
	{
		return m_levelsLoaded;
	}

	std::uint32_t FinestLoaded() const
	{
		return static_cast<std::uint32_t>(m_lods.size()) - m_levelsLoaded;
	}

	// The vertices a draw at the level names, the first of its vertex buffer, as its levels coarsest
	// first lay them out: what the deform pass poses for it. Every vertex loaded at its finest loaded
	// level, or for a model of one level.
	std::uint32_t DrawnVertices(std::uint32_t lod) const
	{
		const std::size_t levels = m_lods.size() - std::min<std::size_t>(lod, m_lods.size());
		if (levels == 0 || levels >= m_levelExtents.size())
			return m_vertexCount;
		return std::min(m_levelExtents[levels - 1].vertices, m_vertexCount);
	}

	// The bytes its vertex, index and stream buffers take with its coarsest n levels, at n - 1.
	const std::vector<std::uint64_t> &LevelBytes() const
	{
		return m_levelBytes;
	}

	// Makes its buffers again with its coarsest n levels, from the CPU copy Upload keeps of a model of
	// more than one, and hands the ones they replace over, as TakeBuffers does. Throws, with nothing
	// changed, for a level count it does not have or a copy it no longer holds.
	void LoadLevels(
	    DeviceContext &deviceContext, std::uint32_t levels, Buffer &vertexBuffer, Buffer &indexBuffer,
	    Buffer &streamBuffer);

	// The CPU copy of the vertices, empty once Upload has freed it.
	const std::vector<Vertex> &Vertices() const
	{
		return m_vertices;
	}

	// The CPU copy of the texture coordinate sets, in set order, empty once Upload has freed it.
	const std::vector<VertexSetStream> &TexCoordSets() const
	{
		return m_texCoordSets;
	}

	// The file it was read from, or the shape it was made as.
	const std::string &Name() const
	{
		return m_name;
	}

	// Hands the buffers and its id in the streamer over (0 for none), leaving the model with none: to
	// whoever frees them once no frame in flight reads them.
	void TakeBuffers(
	    Buffer &vertexBuffer, Buffer &indexBuffer, Buffer &streamBuffer, Buffer &meshletBuffer,
	    std::uint64_t &meshletStream);

	// How many primitives have a material of their own: the most a level has, as each level's draws
	// with the one at its place among the first (MaterialPrimitive).
	std::size_t MaterialPrimitiveCount() const
	{
		std::size_t count = 0;
		for (const ModelLod &lod : m_lods)
			count = std::max<std::size_t>(count, lod.primitiveCount);
		return count;
	}

	// The primitive whose material a primitive of any level draws with.
	uint32_t MaterialPrimitive(uint32_t primitive) const
	{
		for (const ModelLod &lod : m_lods)
			if (primitive >= lod.firstPrimitive && primitive < lod.firstPrimitive + lod.primitiveCount)
				return primitive - lod.firstPrimitive;
		return primitive;
	}

	std::vector<ModelPrimitive> m_primitives{};

	// Finest first.
	std::vector<ModelLod> m_lods{};
	ModelBounds m_bounds{};

	// How high its highest vertex is, in its own space, and half the size of the box about them all,
	// whose middle is the bounds'.
	float m_top{0.0f};
	glm::vec3 m_halfSize{0.0f};

	// The level rays are traced against, finest 0 (Geometry::GltfFile::RayTracingLevel).
	std::uint32_t m_rayLod{0};

	// By primitive, where its triangles are there, a part of no triangles for one with no bake; empty
	// for a model with none (ReadModelOpacity).
	std::vector<Geometry::OpacityPart> m_opacity;

	// For a mesh that is an authored level of detail (Geometry::NodeLevelGroup), one node of a group
	// drawn at the level its distance picks (SelectAuthoredLevels): the group's index in its file, the
	// mesh's level in it, and the group's levels, finest first, each with only its error; no levels
	// for any other mesh.
	std::uint32_t m_levelGroup{0};
	std::uint32_t m_groupLevel{0};
	std::vector<ModelLod> m_groupLods;
	Buffer m_vertexBuffer{};
	Buffer m_indexBuffer{};
	Buffer m_streamBuffer{};

	// The stream table's address on the device, which a draw pushes (assets/shaders/include/draw.glsl).
	VkDeviceAddress m_streamAddress{0};

	// Its meshlets on the device (MeshletGeometry), whose address a meshlet draw pushes, and each
	// primitive of its finest level's run of them; empty for a model drawn on the indexed path.
	Buffer m_meshletBuffer{};
	VkDeviceAddress m_meshletAddress{0};
	std::vector<MeshletRange> m_meshletRanges;

	// A tree far off's parts, which its set owns too and it is drawn by from near (docs/trees.md); and
	// how large its triangles are, in metres: the side of the square that two of its mean one make.
	std::vector<const Model *> m_parts;
	float m_grain{0.0f};

	// Its leaves, as the light under it has them; no area for any other model.
	CanopyTree m_canopy;

	// The material of its pictures (Geometry::TreePicturesPath), which the view draws it by far off;
	// its own triangles are then what rays and the shadow maps have. Empty for any other model.
	std::string m_pictures;

	// Where a tree's part stands in it, once for each time; none for any other model.
	std::vector<GpuTreePlace> m_places;

	// Its id in the streamer, 0 for none.
	std::uint64_t m_meshletStream{0};

	// The cull and group tables m_meshletBuffer holds, its groups marked as its pages' residency has
	// them this frame (MeshletStreamer), shared with a frame the meshlet check has yet to compare,
	// which a model retired meanwhile does not outlive.
	std::shared_ptr<const MeshletCullTables> m_meshletTables;

	// How far its meshlets have cross-faded from the cut before its last pages came to the one its
	// tables mark now (MeshletStreamer::Stream), 1 where they are not fading.
	float m_meshletFade{1.0f};

	// The vertices' address on the device, which the deform pass reads (assets/shaders/deform.comp),
	// and the count its buffer holds: a deformed draw has as many of its own.
	VkDeviceAddress m_vertexAddress{0};
	std::uint32_t m_vertexCount{0};

	// The fewest joints of the skins of the nodes that draw it, which its vertices' joints are within
	// (FromGltf), so a pose of fewer is not its rig's.
	std::size_t m_skinJoints{0};

	// Of those, the last: one for each vertex of a garment that is simulated (Geometry::Garment), this
	// mesh or the one it follows; and
	// how far any of them may hang from where the skin has it, which its draws' bounds are widened by.
	std::size_t m_clothJoints{0};
	float m_clothReach{0.0f};

	// Its mesh's morph targets, and each one's longest position delta, which a morphed draw's bounds
	// are widened by at its weight (MorphedRadius); where the deltas are on the device, in its stream
	// buffer, 0 for a model with none.
	std::uint32_t m_targetCount{0};
	std::vector<float> m_targetReach;
	VkDeviceAddress m_morphAddress{0};

	// Its morph targets as they were read (MorphTargets), for a model made in code: before Upload, by
	// the vertices as Vertices() has them. Throws for a first not one a vertex and one more, deltas not
	// within first's runs or rising through them, or a target past targets.
	void SetMorphTargets(MorphTargets targets);

	// The roles of its sets, in set order (Geometry::MeshSets), which a material's are found among.
	std::vector<std::string> m_texCoordRoles;

	// Each texture coordinate set's fewest texture coordinates a unit of the mesh's surface spans as a
	// device's level of detail reads them, over its triangles at rest, 0 where one's meet at a point:
	// what a texture read through the set is sampled at, at its finest, drawn at a size (MaterialCache,
	// docs/rendering.md, "Streaming textures").
	std::vector<float> m_texCoordDensity;
	std::vector<std::string> m_colorRoles;

	// The meshlet pages its upload places in the pool for good: none once uploaded.
	std::uint32_t PinnedPages() const
	{
		return static_cast<std::uint32_t>(std::ranges::count(m_meshletMap.pinned, true));
	}

  private:
	friend struct ModelSet;

	// m_grain and m_canopy, from its finest triangles.
	void MeasureTree();

	void ReadGltf(const Geometry::GltfFile &file, std::size_t meshIndex, std::size_t skinJoints);

	// The levels laid out coarsest first, so each count of them is a run of the indices and the
	// vertices from the start, the bounds and the vertex count, once the vertices are read or made.
	void Finish();

	// The bytes its coarsest levels take, and its targets' count and reach, from what it holds.
	void MeasureLevels();

	// Its vertex, index and stream buffers with its coarsest n levels, into the members.
	void MakeLevelBuffers(DeviceContext &deviceContext, std::uint32_t levels);

	// The indices and vertices its coarsest n levels take from the start, at n - 1, and their bytes.
	struct LevelExtent
	{
		std::uint32_t indices{0};
		std::uint32_t vertices{0};
	};
	std::vector<LevelExtent> m_levelExtents;
	std::vector<std::uint64_t> m_levelBytes;
	std::uint32_t m_levelsLoaded{0};

	// What Upload names its buffers for the validation layer.
	std::string m_bufferName;

	// Its meshlets were kept for a pool with no room yet for its pinned pages (PlaceMeshlets).
	bool m_meshletsWaiting{false};

	std::vector<Vertex> m_vertices{};
	std::vector<uint32_t> m_indices{};
	std::vector<VertexSetStream> m_texCoordSets;
	std::vector<VertexSetStream> m_colorSets;
	MorphTargets m_morph;
	std::vector<std::byte> m_meshletBytes;
	std::vector<std::vector<std::byte>> m_meshletPages;
	MeshletPageMap m_meshletMap;
	std::shared_ptr<const MeshletPageSource> m_meshletSource;
	std::string m_name;
};

// A cooked model file's meshlets (docs/rendering.md, "The meshlet page file"): its page file, read as
// its head alone (a test's read whole keeps its page data) and shared with each mesh's page source;
// its pages decoded, a vector a page of the file's, empty for one left to stream; and where the page
// file is, for the rest: its virtual path, the file its head was read from, and where its page data
// starts.
struct ModelMeshlets
{
	std::shared_ptr<const Geometry::MeshletFile> pFile;
	std::vector<std::vector<std::byte>> decoded;
	std::string path;
	Vfs::FileInfo info;
	std::uint64_t dataOffset{0};
};

// The slot's bytes of the source's page, read by range from the file the source's head was, and
// decoded. Throws naming the page file when it is no longer that file, as after a cook replaced it,
// or the page does not decode to what its meshlets hold.
std::vector<std::byte> ReadMeshletPageSlot(
    const Vfs::FileSystem &files, const MeshletPageSource &source, std::uint32_t page);

// Whether the file's page is pinned: it holds a meshlet of a group simplified no further, so its part
// always has a cut to draw (MeshletPageMap).
bool IsPinnedMeshletPage(const Geometry::MeshletFile &file, std::size_t page);

// Decodes the file's pinned pages, or with all every page, from the page data the file holds (a file
// read whole, as the tests read one), each only as large as it decodes to, so
// what is held grows with what was checked, and refuses, naming the file, pages that decode to more
// than kMeshletDecodedLimit together.
void DecodeMeshletPages(ModelMeshlets &meshlets, std::string_view name, bool all = false);

// The most a model's pages decoded with it come to, which its load holds at once: a bound on what a
// page file's counts can make it allocate.
inline constexpr std::size_t kMeshletDecodedLimit = std::size_t{1} << 32;

// The meshlets of a cooked GLB, from the page file beside it in the GLB's own mount (<name>.meshlets
// for <name>.glb) when the two are a pair: its cook key the GLB's, and each of its parts a primitive
// of the GLB's with no joints and as many vertices. Null for a GLB that was not cooked; null, with a
// warning naming both files, for one whose mount has no page file, or whose page file is not its
// pair, is malformed or does not decode: the model then draws on the indexed path. So a mod's GLB
// never draws the base game's meshlets, and a hot reload that finds half a cook draws indexed until
// the cook ends. The page file is read by range, never whole: its head (Geometry::ReadMeshletHead),
// then the runs of its pinned pages, dataOffset being the head's length. On the I/O worker, after the
// GLB is read.
std::unique_ptr<const ModelMeshlets> ReadModelMeshlets(
    const Vfs::FileSystem &files, const Geometry::GltfFile &glb);

// One mesh's meshlets of a model file, laid out for the meshlet stages (assets/shaders/include/
// meshlets.glsl): the header, the cull table of each of the mesh's parts' meshlets in the file's
// order, their groups, renumbered from 0 as the cull entries name them, their draw entries, and the
// page table, an entry for each of its parts' pages in the file's order; and each page as its slot
// holds it, its stream table and then its decoded bytes. A page's table places each
// texture coordinate and colour set as the model's stream table does (TEXCOORD_n and COLOR_n), with
// the mesh's range on a texture coordinate set, and its POSITION and NORMAL after them; a set the
// page's part lacks reads 0, and a colour 1, as the model's loader reads them. Empty for a mesh with
// no parts. Throws naming the file for a mesh only some of whose finest primitives have parts, for
// meshlets past kMeshletMaxVertices or kMeshletMaxTriangles, and for a stream of a type the stages
// do not read: such a model draws on the indexed path.
MeshletGeometry PackMeshlets(
    const ModelMeshlets &meshlets, const Geometry::GltfFile &glb, std::size_t mesh);

// A model file's geometry: a Model for each of its meshes that a node draws, or that is a part of the
// tree it is, by the mesh's index in the file, and null for any other, and for a garment that is only
// simulated, for a finished mesh to follow. A rig's mesh nodes
// (Animation::RigMesh) name their meshes by the same index, and every node drawing one mesh shares its
// Model. The node hierarchy, skins and clips are the animation module's to read from the same parse
// (Animation::ReadGltfRig), so the file is read once for both. A procedural shape is a set of one.
struct ModelSet
{
	std::vector<std::unique_ptr<Model>> meshes;

	// The version of the model file it was made from (Geometry::GltfFile::Stamp); a rig's pose of
	// another parse is not drawn with it (CollectDraws). 0 for a procedural shape.
	std::uint64_t source{0};

	// Throws naming the file; logs a warning for a file that was not cooked.
	static std::unique_ptr<ModelSet> FromGltf(const Geometry::GltfFile &file);

	// The model of the mesh at index, or null for one the file has not or no node draws.
	const Model *Mesh(std::size_t index) const
	{
		return index < meshes.size() ? meshes[index].get() : nullptr;
	}
};

// What cuts a material out (Geometry::HashOf) by a texture of one mount: a bake is good for no other's.
std::uint64_t CutOutIn(std::uint64_t cutOut, std::size_t mount);

// The models' m_opacity, from the file beside the GLB in its own mount (<name>.opacity) where there is
// one. One of another cook, or malformed, is warned of and not used: a ray then looks into the
// textures. On the I/O worker.
void ReadModelOpacity(const Vfs::FileSystem &files, const Geometry::GltfFile &glb, ModelSet &models);
} // namespace Jettison::Render
