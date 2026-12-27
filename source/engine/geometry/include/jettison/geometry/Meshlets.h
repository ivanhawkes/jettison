#pragma once

#include <glm/vec3.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Jettison::Geometry
{
class GltfFile;

// How a model's static meshes are cut into meshlets (docs/rendering.md, "The meshlet page file").
struct MeshletSettings
{
	// 128 vertices and 128 triangles: of the three sizes measured on the test content's dense meshes,
	// the one whose meshlets are fullest, 99% of their triangles against 74 to 82% for 64 and 124 or
	// 128 and 256 (docs/rendering.md, "The meshlet page file"). Timed on a GPU once J40 draws them.
	static constexpr std::uint32_t kDefaultMaxVertices = 128;

	static constexpr std::uint32_t kDefaultMaxTriangles = 128;

	// A meshlet's local indices are a byte each.
	static constexpr std::uint32_t kLargestMaxVertices = 256;

	// clusterlod's bounds.
	static constexpr std::uint32_t kLargestMaxTriangles = 256;

	static constexpr std::uint32_t kLeastMaxTriangles = 4;

	std::uint32_t maxVertices{kDefaultMaxVertices};

	std::uint32_t maxTriangles{kDefaultMaxTriangles};

	// Whether the model is leaves, thin and apart from each other, whose coarser meshlets grow to cover
	// what those they came from did: simplified as a surface is, a crown goes bare far off. It says how
	// the file is cut and not how it is read, so a file does not hold it.
	bool leaves{false};

	bool operator==(const MeshletSettings &) const = default;
};

// Whether CookMeshlets takes them: maxVertices within [3, 256], maxTriangles within [4, 256].
bool IsValid(const MeshletSettings &settings);

// A sphere round what it bounds, in the mesh's units, and the geometric error of what it bounds: the
// furthest its surface strays from the finest level's. FLT_MAX for a group simplified no further.
struct MeshletBounds
{
	glm::vec3 centre{};
	float radius{};
	float error{};

	bool operator==(const MeshletBounds &) const = default;
};

// One of a part's vertex attributes as its pages hold it, as the cooked GLB's accessor stores it: a
// glTF component type and count, normalised or not, each vertex stride bytes, a multiple of 4.
struct MeshletStream
{
	std::string name;
	std::uint32_t componentType{};
	std::uint32_t components{};
	bool normalized{};
	std::uint32_t stride{};

	bool operator==(const MeshletStream &) const = default;
};

// The hierarchy of one static primitive of the finest level of a mesh: a DAG of groups of meshlets,
// each meshlet simplified from a group of finer ones, and over its groups a tree for each depth.
// Every index below is the file's, into its tables, and lies within the part's own range of them.
struct MeshletPart
{
	std::uint32_t mesh{};
	std::uint32_t primitive{};

	// The finest level's vertices the meshlets were cut from.
	std::uint32_t vertexCount{};

	std::uint32_t firstStream{};
	std::uint32_t streamCount{};

	// The first depthCount nodes are the roots of the trees, the finest depth's first.
	std::uint32_t firstNode{};
	std::uint32_t nodeCount{};
	std::uint32_t depthCount{};

	std::uint32_t firstGroup{};
	std::uint32_t groupCount{};
	std::uint32_t firstMeshlet{};
	std::uint32_t meshletCount{};
	std::uint32_t firstPage{};
	std::uint32_t pageCount{};

	bool operator==(const MeshletPart &) const = default;
};

// A node of a depth's tree over its groups: a leaf names one group, and an inner node has children,
// its bounds holding theirs and its error the largest of theirs.
struct MeshletNode
{
	MeshletBounds bounds;

	// The group of a leaf; -1 for an inner node.
	std::int32_t group{};

	std::uint32_t firstChild{};
	std::uint32_t childCount{};

	bool operator==(const MeshletNode &) const = default;
};

// Meshlets simplified together, whose borders with other groups were locked so that any cut through
// the DAG meets without cracks. Its bounds' error is that of its simplified meshlets, the ones whose
// refined group it is.
struct MeshletGroup
{
	MeshletBounds bounds;
	std::uint32_t depth{};
	std::uint32_t firstMeshlet{};
	std::uint32_t meshletCount{};

	bool operator==(const MeshletGroup &) const = default;
};

// A meshlet is drawn at an error threshold when its own group's error is over it and its refined
// group's is not (or it has none): the cut the threshold makes.
struct Meshlet
{
	// For culling: the sphere round its triangles, the error that of the group it was simplified in.
	MeshletBounds bounds;

	// The cone its triangles face within, in the mesh's space (meshopt_computeMeshletBounds), for
	// culling a meshlet turned wholly away: a unit axis, and a cutoff, the sine of the widest angle
	// between a triangle's normal and the axis, so 0 for a flat meshlet. A viewer at v sees none of its
	// triangles' fronts when dot(centre - v, axis) >= cutoff * |centre - v| + radius. A cutoff of 1
	// is a meshlet facing too widely to cull, whose axis may be zero.
	glm::vec3 coneAxis{};
	float coneCutoff{1.0f};

	// The group it was simplified from, finer than its own; -1 for one of the finest level's.
	std::int32_t refined{};

	std::uint32_t group{};
	std::uint32_t page{};

	// Within its page's vertices and triangles, which its page's meshlets fill in turn.
	std::uint32_t firstVertex{};
	std::uint32_t vertexCount{};
	std::uint32_t firstTriangle{};
	std::uint32_t triangleCount{};

	bool operator==(const Meshlet &) const = default;
};

// A page's bytes are encoded at offset within the file's page data, and decode to at most
// kMeshletPageBytes (DecodeMeshletPage).
struct MeshletPage
{
	std::uint64_t offset{};
	std::uint32_t size{};
	std::uint32_t vertexCount{};
	std::uint32_t firstMeshlet{};
	std::uint32_t meshletCount{};

	bool operator==(const MeshletPage &) const = default;
};

// The most a page decodes to: the size of the pool's pages, which the streaming of J43 reads into,
// Nanite's. It holds 29 full meshlets of the default size whose vertex is a position, normal, tangent
// and texture coordinate (32 bytes).
inline constexpr std::uint32_t kMeshletPageBytes = 128 * 1024;

// A model's meshlet page file, <name>.meshlets beside its cooked GLB, whose cook key it repeats: the
// hierarchy of each static primitive of each mesh's finest level, and the pages its meshlets are in.
struct MeshletFile
{
	std::string cookKey;
	MeshletSettings settings;
	std::vector<MeshletPart> parts;
	std::vector<MeshletStream> streams;
	std::vector<MeshletNode> nodes;
	std::vector<MeshletGroup> groups;
	std::vector<Meshlet> meshlets;
	std::vector<MeshletPage> pages;

	// Every page's encoded bytes, each at its page's offset.
	std::vector<std::byte> pageData;

	bool operator==(const MeshletFile &) const = default;
};

// The page file of a model the cook wrote (CookModel), read back: each primitive of each mesh's finest
// level with no JOINTS_0, cut into meshlets by clusterlod with the primitive's vertices where they
// meet another primitive's triangles locked, so the mesh's primitives stay joined at every cut. A
// meshlet's vertices hold every attribute the primitive has, stored as the GLB stores it. A
// terrain's tile has the vertices of every edge only one triangle has locked too, so it meets the
// tiles beside it whatever cut each is at, and its normals weighed as its shape is, so a fold's light
// is not drawn out over the flat ground beside it. The same file, settings and key
// give the same bytes. Throws std::runtime_error naming the file for settings out of range, and for a
// meshlet or page past what the format holds.
MeshletFile CookMeshlets(
    const GltfFile &cooked, const MeshletSettings &settings, std::string_view cookKey,
    bool terrainTile = false);

// The file's bytes. Throws std::runtime_error, naming the file, for a file ReadMeshletFile would
// refuse.
std::vector<std::byte> WriteMeshletFile(const MeshletFile &file, std::string_view name);

// The bytes at a page file's start that give the length of its head: its magic and that length, a
// 64-bit count of the bytes from the file's start to its page data.
inline constexpr std::size_t kMeshletPrefixBytes = 12;

// The length of the head of the file whose first bytes are prefix (kMeshletPrefixBytes of them, or
// the file's if it is shorter), and which is fileSize bytes long: what ReadMeshletHead takes, for a
// read by range. Throws std::runtime_error naming the file for bytes that are not a meshlet file, cut
// short, or giving a head longer than the file or shorter than the prefix.
std::uint64_t ReadMeshletHeadSize(
    std::span<const std::byte> prefix, std::uint64_t fileSize, std::string_view name);

// The file's head, which is everything before its page data (the file's first bytes, as long as
// ReadMeshletHeadSize says), with pageData empty, of a file fileSize bytes long: every check
// ReadMeshletFile makes of it, the page table's ranges against the fileSize - head.size() bytes of
// page data the file holds. So a loader reads the head and then the pages it wants by range, and
// never the whole file. Throws as ReadMeshletFile does, and for a head whose length is not the one it
// declares or whose records end before it does.
MeshletFile ReadMeshletHead(
    std::span<const std::byte> head, std::uint64_t fileSize, std::string_view name);

// The file the bytes hold, its head by ReadMeshletHead. Throws std::runtime_error naming the file for
// bytes that are not one, cut short or with bytes left over; settings out of range; and any range,
// index or count that does not lie within what the file holds: parts that do not tile the tables in
// order, a stream whose stride is not a multiple of 4 or is under its attribute's size or past 256, a
// node, group, meshlet or page that names one outside its part, a meshlet's cone whose axis or cutoff
// is not a number or is outside [-1, 1] or [0, 1], a page's meshlets that do not fill its vertices and
// triangles in turn, or decode past kMeshletPageBytes, a meshlet past the settings' vertices or
// triangles, a page's bytes outside the page data, and an error or radius that is negative or not a
// number.
MeshletFile ReadMeshletFile(std::span<const std::byte> bytes, std::string_view name);

// A page decoded: for each of its part's streams in turn, its vertices' values at the stream's stride;
// then each meshlet's triangles in turn, three local vertex indices a byte each, the whole padded to
// 4 bytes.
// Throws std::runtime_error naming the file and page for bytes that do not decode, and for a local
// index past its meshlet's vertices.
std::vector<std::byte> DecodeMeshletPage(
    const MeshletFile &file, std::size_t page, std::string_view name);

// The same from the page's encoded bytes alone, as a ranged read of the file returns them, for a file
// whose page data was not kept: they are the page's size. Throws as the other, and for bytes not the
// page's size.
std::vector<std::byte> DecodeMeshletPage(
    const MeshletFile &file, std::size_t page, std::span<const std::byte> encoded,
    std::string_view name);
} // namespace Jettison::Geometry
