#pragma once

#include <fastgltf/parser.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace fastgltf
{
class Asset;
struct Mesh;
struct Primitive;
} // namespace fastgltf

namespace Jettison::Geometry
{
// The extensions a file may use (Cook.h writes some of them), which the reader enables, and the cook
// too, so a source it reads lists its references as the reader would. A file that does not use them
// parses the same. The parser fills only these extensions' fields, so one added here whose indices it
// fills needs them in GltfFile.cpp's CheckIndices.
inline constexpr auto kGltfExtensions =
    fastgltf::Extensions::EXT_meshopt_compression | fastgltf::Extensions::KHR_mesh_quantization |
    fastgltf::Extensions::KHR_texture_basisu | fastgltf::Extensions::KHR_materials_emissive_strength |
    fastgltf::Extensions::KHR_materials_ior | fastgltf::Extensions::KHR_materials_specular |
    fastgltf::Extensions::KHR_materials_clearcoat | fastgltf::Extensions::KHR_materials_sheen |
    fastgltf::Extensions::KHR_materials_anisotropy | fastgltf::Extensions::KHR_materials_transmission |
    fastgltf::Extensions::KHR_materials_volume |
    fastgltf::Extensions::KHR_materials_diffuse_transmission;

// The most vertices, and indices, a file's primitives give its readers together, each primitive
// counted as often as a reader reads it: once for each node naming its mesh, as the bake reads them,
// and once for a mesh no node names, which the cook still cooks; primitives that share their vertices
// (FirstSharing) for their vertices once, as the renderer and the bake read them, a cooked file's
// levels among them; a morph target's attributes by the values they hold, a sparse one's with no
// view below it its sparse values, as the renderer reads them; and a primitive with no indices drawn
// by as many as it has vertices. As many as
// a decoded view at its limit (256 MiB) holds, so naming one accessor from many primitives or nodes
// costs no more than one primitive of that view: a 500-byte file of four primitives naming 22 million
// vertices each once made the cook take 5.8 GiB. The cook, which reads sharing primitives apart,
// holds its source to kMaxReadVertices counted so, and what it writes to Parse.
inline constexpr std::size_t kMaxReadVertices = 22'369'621;

inline constexpr std::size_t kMaxReadIndices = 67'108'864;

// The most texture coordinate sets a mesh has, and the most colour sets: a material reads its sets
// through its sixteen texture slots, and the art standards hold a mesh to eight
// (docs/rendering.md, "Texture coordinate sets").
inline constexpr std::size_t kMaxVertexSets = 8;

// The role a mesh's only set of a kind plays when its cook settings name none, and the role a
// material reads when it names none.
inline constexpr std::string_view kDefaultTexCoordRole = "unique";

inline constexpr std::string_view kDefaultColorRole = "base";

// The role of the colour set that holds a skin mesh's thickness behind each vertex, in metres in its
// red channel, which the cook bakes (BakeThickness) and the skin's light through reads (J105).
inline constexpr std::string_view kThicknessRole = "thickness";

// The prefixes of nodes with a role, as Manifest's art standards name them. A collision- node's mesh is
// its model's collision shape, baked into the collision file and not drawn (docs/physics.md, "A model's
// collision shape"); a socket- node is an empty that marks where something attaches.
inline constexpr std::string_view kCollisionNodePrefix = "collision-";

inline constexpr std::string_view kSocketNodePrefix = "socket-";

// The most wrinkle regions a mesh has: four, a mask's channels, for each mask a wrinkle map reads, at
// most twelve such (docs/characters.md, "Wrinkle maps"). A MetaHuman's head has eleven, ten masks of
// which one creases two maps (measured on Betty's, 2026-12-03); twelve are three palette matrices.
inline constexpr std::size_t kMaxWrinkleRegions = 48;

// The prefix of a morph target that is a wrinkle region's own channel, wrinkle.<region>: a shape key
// with no deltas the artist keys on Blender's timeline, whose weight track glTF exports.
inline constexpr std::string_view kWrinkleShapePrefix = "wrinkle.";

// The prefix of a morph target that is a control rig's control, ctrl.<control>
// (CTRL_expressions.jawOpen): a shape key with no deltas, as a wrinkle region's channel is, whose
// weight track carries the control in a clip (docs/characters.md, "RigLogic in the engine").
inline constexpr std::string_view kControlShapePrefix = "ctrl.";

// A shape that drives a wrinkle region: its name among its mesh's targets, and its weight's gain.
struct WrinkleDriver
{
	std::string shape;
	float gain{};
};

// A region of a face whose creases fade in on their own (docs/characters.md, "Wrinkle maps"): its name,
// and the shapes that drive it.
struct WrinkleRegion
{
	std::string name;
	std::vector<WrinkleDriver> drivers;
};

// A material's subsurface, as Blender's Principled BSDF sets it and its custom properties carry it
// (docs/rendering.md, "Skin"): the share of the diffuse lobe that scatters, the distance each colour
// scatters to, and the scale on it, in the model's units. Blender's defaults where they are left out.
struct MaterialSubsurface
{
	float weight{0.0f};
	std::array<float, 3> radius{1.0f, 0.2f, 0.1f};
	float scale{0.05f};
};

// A moment in a clip, by its name, at time seconds into it.
struct ClipMark
{
	std::string name;
	float time{};
};

// A clip's events, in time order, a tie by name, and its ground velocity, in metres a second on the
// model's axes, when given (docs/animation.md, "Clip events"; docs/characters.md, "Sync markers and
// clip speed").
struct ClipMarks
{
	std::vector<ClipMark> events;
	std::optional<std::array<float, 3>> velocity;
};

// A texture coordinate set as a reader takes it: its role, empty for one nothing names, and how a
// value its accessor gives maps back to the set's own, offset + scale * value, the cook having
// quantised it to 16 bits over its range.
struct TexCoordSet
{
	std::string role;
	std::array<float, 2> offset{0.0f, 0.0f};
	std::array<float, 2> scale{1.0f, 1.0f};
};

// A mesh's sets in their order, TEXCOORD_0 and COLOR_0 first.
struct MeshSets
{
	std::vector<TexCoordSet> texCoords;
	std::vector<std::string> colors;
};

// A level of detail of one mesh: a run of its primitives and its geometric error, the furthest its
// surface strays from the finest level's, in the mesh's own units. Every level has the primitives
// the first has, in the same order and with the same materials.
struct MeshLevel
{
	std::uint32_t firstPrimitive{};
	std::uint32_t primitiveCount{};
	float error{};
};

// An authored level of detail is a node of its own, with a mesh, skin and shapes of its own: a group of
// them, finest first, is one thing drawn at the level its distance picks (docs/characters.md, "J77.
// Authored levels of detail"). Its name is its nodes' name less the "_lod<N>" mark (kLevelNodeMark),
// and errors, one a node, is the furthest each node's mesh strays from the first's, in the mesh's own
// units: 0 for the first and never less than the one before.
struct NodeLevelGroup
{
	std::string name;
	std::vector<std::uint32_t> nodes;
	std::vector<float> errors;
};

// The mark in a node's name that makes it a level: name_lod<N> or name_lod<N>_more, N in decimal.
inline constexpr std::string_view kLevelNodeMark = "_lod";

// The most levels a group has, twice a MetaHuman's head's eight: each of its models holds the group's
// errors (the renderer's Model::m_groupLods), so a file's groups cost their levels squared.
inline constexpr std::size_t kMaxGroupLevels = 16;

// A glTF model file, cooked (Cook.h) or not, parsed once. A cooked file's compressed buffer views are
// decoded here, so fastgltf's accessor tools read them as any other's, and its meshes' levels are
// read from their extras. Every node's transform is a fastgltf::TRS, one given as a matrix decomposed,
// a mirror's X scale negative.
class GltfFile
{
  public:
	// A binary .glb, or a .gltf. A buffer in a file of its own is read from directory, at its URI
	// relative to it; with no directory (a resource, whose bytes are all it is given) such a buffer is
	// refused; only as much of its file is read as the buffer declares, and a file several buffers
	// name is read once. Images in files of their own are left as URIs. Throws std::runtime_error
	// naming the file for another extension, bytes that are not glTF, a buffer's URI that is absolute,
	// climbs out of the directory (..) or leads out of it through a symbolic link (Core::FileWithin), a
	// buffer file that cannot be read or is shorter than the buffer, buffer files declared longer than
	// 1 GiB together, a compressed view whose stride or count breaks EXT_meshopt_compression, that
	// lies outside its buffers, that decodes to more than 256 MiB, whose bytes are fewer than
	// meshoptimizer 1.3's codec needs for what it claims to decode to, or that does not decode,
	// fallback buffers that decode to more than 1 GiB together, compressed views that name the same
	// bytes of a stream, a view outside its buffer, an accessor with no view (all zeros) that is
	// neither sparse nor a morph target's, that is sparse but not a morph target's (Blender writes
	// shape keys so; nothing else is), whose sparse indices or values lie outside their views or whose
	// indices do not rise within its count, that lies outside its view or buffer, or is a type or
	// component type glTF 2.0 (with KHR_mesh_quantization) does not allow its use, a morph target's
	// attribute whose count is not its primitive's, a mesh whose primitives have different numbers of
	// targets, a mesh's or node's weights that are not one a target, target names (TargetNames) that
	// are not strings, one a target, wrinkle regions (WrinkleRegions) more than kMaxWrinkleRegions,
	// named twice, unnamed with drivers, whose drivers name a shape twice, a shape the mesh lacks or a
	// wrinkle region's, or whose gains are not floats, a wrinkle.<region> target naming a region the
	// mesh lacks, primitives that give the readers more than kMaxReadVertices vertices or
	// kMaxReadIndices indices together, clips whose channels give the rig reader more than 16,777,216
	// keys together (each channel's sampler's times and values), any index naming what the file lacks,
	// nodes that are not trees, a primitive whose attributes differ in count, and levels that are
	// empty, whose finest error is not 0, that have an error past a float's range or less than the
	// finer level's, or do not cover their mesh's primitives, and a level group (FindLevelGroups) that
	// skips a level, repeats one, whose nodes differ in transform, or whose mesh another node draws,
	// and a cooked file's groups (LevelGroups) that are not each at least two nodes in range, in no
	// other group, each drawing a mesh of one level, with as many errors as nodes, the first 0, each
	// within a float's range and none less than the one before, or that are not the groups its node
	// names make, and a material's extras whose library material is not a string or is empty, or whose
	// subsurface (Subsurface) has a weight outside 0 to 1, or a radius that is not three numbers, or a
	// radius or scale that is negative or past a float's range, and a clip's extras whose events
	// (Marks) are not each a name, not empty, to a time or a list of times, each finite, not negative
	// and within a float's range, or whose velocity is not three finite numbers within a float's range.
	// A file it returns can be read by fastgltf's accessor tools, as the type its use allows and at any
	// index it holds, without reading outside its buffers.
	static std::unique_ptr<GltfFile> Parse(
	    std::span<const std::byte> bytes, std::string_view name,
	    const std::filesystem::path &directory = {});

	~GltfFile();

	GltfFile(const GltfFile &) = delete;

	GltfFile &operator=(const GltfFile &) = delete;

	// fastgltf's asset, for a reader that links fastgltf itself; it owns its buffers.
	const fastgltf::Asset &Asset() const
	{
		return *m_pAsset;
	}

	// The virtual path it was read from, for errors.
	const std::string &Name() const
	{
		return m_name;
	}

	// A mesh's levels, finest first. A file that was not cooked has one level a mesh, of all its
	// primitives and error 0.
	std::span<const MeshLevel> Levels(std::size_t mesh) const
	{
		return m_levels.at(mesh);
	}

	// A mesh's sets: as its cook extras name them, or for a file that was not cooked, as many as
	// SetCount finds up to kMaxVertexSets, the first of each kind by its default role and the rest
	// by none.
	const MeshSets &Sets(std::size_t mesh) const
	{
		return m_sets.at(mesh);
	}

	// The groups of authored levels of detail, in name order: from the extras of a cooked file, and for
	// one that was not cooked, as FindLevelGroups finds them with every level but the finest of error
	// the largest float, so the finest is drawn, as a file not cooked is one level, exact. Every node
	// of a group draws a mesh of one level.
	std::span<const NodeLevelGroup> LevelGroups() const
	{
		return m_levelGroups;
	}

	// The names of a mesh's morph targets, one a target, every primitive of a mesh having the same
	// targets: its extras' targetNames, or for a mesh with targets that has none, "0", "1" and so on,
	// with a warning naming the file. Empty for a mesh with no targets.
	const std::vector<std::string> &TargetNames(std::size_t mesh) const
	{
		return m_targetNames.at(mesh);
	}

	// A mesh's wrinkle regions, as its extras give them, four a mask a wrinkle map reads, in the maps'
	// order and each map's masks' (docs/characters.md, "Wrinkle maps"); an unnamed one is a channel no
	// region uses. None for a mesh whose extras give none.
	const std::vector<WrinkleRegion> &WrinkleRegions(std::size_t mesh) const
	{
		return m_wrinkleRegions.at(mesh);
	}

	// A material's subsurface, as its extras give it; none for a material whose extras give none.
	const std::optional<MaterialSubsurface> &Subsurface(std::size_t material) const
	{
		return m_subsurfaces.at(material);
	}

	// The virtual path of the library material a material binds, as its cook extras name it
	// (CookModel's library); empty for a material that binds none, as every one of a file that was not
	// cooked.
	const std::string &LibraryMaterial(std::size_t material) const
	{
		return m_libraryMaterials.at(material);
	}

	// A clip's events and velocity, as its extras give them (Extras.h); none for a clip whose extras
	// give none.
	const ClipMarks &Marks(std::size_t clip) const
	{
		return m_clipMarks.at(clip);
	}

	// What the cook wrote it from (CookModel's cookKey); empty for a file that was not cooked.
	const std::string &CookKey() const
	{
		return m_cookKey;
	}

	// A hash of the bytes it was parsed from: what is made from the same file (a model's geometry and
	// the rig that poses it, each from a parse of its own) carries it, so the two are known to be of
	// one version of the file. A .gltf's buffer files are not in it, only its JSON.
	std::uint64_t Stamp() const
	{
		return m_stamp;
	}

  private:
	GltfFile(std::unique_ptr<fastgltf::Asset> pAsset, std::string name);

	std::unique_ptr<fastgltf::Asset> m_pAsset;
	std::string m_name;
	std::vector<std::vector<MeshLevel>> m_levels;
	std::vector<NodeLevelGroup> m_levelGroups;
	std::vector<MeshSets> m_sets;
	std::vector<std::vector<std::string>> m_targetNames;
	std::vector<std::vector<WrinkleRegion>> m_wrinkleRegions;
	std::vector<std::string> m_libraryMaterials;
	std::vector<std::optional<MaterialSubsurface>> m_subsurfaces;
	std::vector<ClipMarks> m_clipMarks;
	std::string m_cookKey;
	std::uint64_t m_stamp{0};
};

// Whether two primitives read the same accessors for every attribute and morph target, so a reader
// reads their vertices once: a cooked file's levels of one source primitive, or a mesh split by
// material over one set of vertices. A normal the renderer or the cook makes is summed over all such
// primitives' triangles, so a cooked and an uncooked file shade alike across the split.
bool SameVertices(const fastgltf::Primitive &a, const fastgltf::Primitive &b);

// How many sets of a kind a mesh has, its prefix TEXCOORD_ or COLOR_: the first n from 0 that none of
// its primitives has an attribute for.
std::size_t SetCount(const fastgltf::Mesh &mesh, std::string_view prefix);

// For each of a mesh's primitives, the first that shares its vertices (SameVertices), itself if no
// earlier one does: found through a sorted map, so a mesh of many primitives costs no more than
// sorting them.
std::vector<std::size_t> FirstSharing(const fastgltf::Mesh &mesh);

// The authored levels of detail in a file's nodes: a node that draws a mesh and has "_lod<N>"
// (kLevelNodeMark) in its name, followed by the name's end or by "_", is level N of the group named by
// its name less that mark (head_lod0_mesh is level 0 of head_mesh), among the nodes with its parent, or
// among the roots, of those the default scene draws (SceneNodes); a collision- node is none, and a
// node another scene alone reaches neither joins a group nor counts as drawing its mesh. A single node
// is no group. Groups are in name order, a tie by their finest node, their nodes by level, their errors
// those of a file not cooked (LevelGroups). Throws std::runtime_error naming name, the file, for a
// group that does not have each of the levels from 0 to its last once, whose nodes differ in local
// transform by more than a tolerance, or one of whose meshes is drawn by another node too. Nodes'
// children must be in range.
std::vector<NodeLevelGroup> FindLevelGroups(const fastgltf::Asset &asset, std::string_view name);

// The nodes the file's scene draws, by index: those its default scene reaches, or scene 0's when it
// names none, as the collision bake reads it, so a model's drawn meshes are its collision's; every
// node of a file with no scene. Another scene's nodes and nodes in none are not drawn.
std::vector<bool> SceneNodes(const fastgltf::Asset &asset);

// Whether a path names a glTF model by its extension, .gltf or .glb in any case: the files
// GltfFile::Parse reads, and the cook cooks as models.
bool IsGltf(std::string_view path);
} // namespace Jettison::Geometry
