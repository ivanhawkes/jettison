#pragma once

#include <fastgltf/parser.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <jettison/geometry/Garment.h>
#include <jettison/geometry/PoseDriver.h>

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
    fastgltf::Extensions::EXT_meshopt_compression | fastgltf::Extensions::EXT_mesh_gpu_instancing |
    fastgltf::Extensions::KHR_mesh_quantization | fastgltf::Extensions::KHR_texture_basisu |
    fastgltf::Extensions::KHR_materials_emissive_strength | fastgltf::Extensions::KHR_materials_ior |
    fastgltf::Extensions::KHR_materials_specular | fastgltf::Extensions::KHR_materials_clearcoat |
    fastgltf::Extensions::KHR_materials_sheen | fastgltf::Extensions::KHR_materials_anisotropy |
    fastgltf::Extensions::KHR_materials_transmission | fastgltf::Extensions::KHR_materials_volume |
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
// collision shape"); a socket- node is an empty that marks where something attaches. A room- and a
// door- node are empties whose box, from -1 to 1 on their axes, is a room's and an opening's, for what
// is heard (docs/rooms-and-doors.md).
inline constexpr std::string_view kCollisionNodePrefix = "collision-";

inline constexpr std::string_view kSocketNodePrefix = "socket-";

inline constexpr std::string_view kRoomNodePrefix = "room-";

inline constexpr std::string_view kDoorNodePrefix = "door-";

// A capsule- node is an empty under a bone that stands for a part of the body, for a garment to lie on
// (docs/characters.md, "Clothes"): a capsule along its Y, its X scale the radius and its Y scale half
// its length, its round ends within it; and with a Z scale other than its X's as deep as that is, and
// what else its extras say of it (RodMark).
inline constexpr std::string_view kCapsuleNodePrefix = "capsule-";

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

// A clip's channel that moves a camera's vertical field of view, in radians: KHR_animation_pointer's
// /cameras/<n>/perspective/yfov, as Blender writes an animated lens. fastgltf reads no pointer, so the
// file's reader finds them itself and leaves each a channel of no node, which glTF has readers ignore.
// The cook, which writes with fastgltf, keeps none.
struct ZoomChannel
{
	std::size_t channel{};
	std::size_t camera{};
};

// A clip's events, in time order, a tie by name, and its ground velocity, in metres a second on the
// model's axes, when given (docs/animation.md, "Clip events"; docs/characters.md, "Sync markers and
// clip speed"); and its channels that zoom a camera.
struct ClipMarks
{
	std::vector<ClipMark> events;
	std::optional<std::array<float, 3>> velocity;
	std::vector<ZoomChannel> zooms{};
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

// A level of detail of one mesh: a run of its primitives; its geometric error, by which it is chosen,
// how far the simplifier reckons its surface strays from the finest level's; and how far it was
// measured to at its furthest, up to several times that; both in the mesh's own units. Every level has
// the primitives the first has, in the same order and with the same materials.
struct MeshLevel
{
	std::uint32_t firstPrimitive{};
	std::uint32_t primitiveCount{};
	float error{};
	float stray{};
};

// The coarsest of the levels, finest first, whose error is within the most: the one rays are traced
// against (docs/rendering.md, "Ray tracing"). The finest where none is.
template <typename Levels> std::uint32_t CoarsestWithin(const Levels &levels, float mostError)
{
	std::uint32_t coarsest = 0;
	for (std::uint32_t level = 0; level < levels.size(); ++level)
		if (levels[level].error <= mostError)
			coarsest = level;
	return coarsest;
}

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
	// relative to it, only as far as the buffer declares, a file several buffers name read once; a URI
	// that is absolute, climbs out of the directory (..) or leads out through a symbolic link
	// (Core::FileWithin) is refused, and with no directory (a resource, whose bytes are all it is
	// given) so is any such buffer. Images in files of their own are left as URIs.
	//
	// Throws std::runtime_error naming the file for whatever it refuses: another extension, bytes that
	// are not glTF, and every format rule and limit "The cooked model" in docs/rendering.md gives with
	// its reason (views, accessors, compression, morph targets, levels and level groups, materials,
	// subsurface, wrinkle regions, pose drivers and clip extras). The limits a caller may meet: buffer
	// files of 1 GiB together, a compressed view decoding to 256 MiB and the fallbacks to 1 GiB
	// together, kMaxReadVertices and kMaxReadIndices over all primitives, 16,777,216 clip keys,
	// kMaxWrinkleRegions a mesh, kMaxDriverPoses a pose driver and kMaxGroupLevels a level group.
	//
	// A file it returns can be read by fastgltf's accessor tools, as the type its use allows and at any
	// index it holds, without reading outside its buffers. An accessor has a view, or is a morph
	// target's: such a one may have no view and hold only zeros (the cook writes a target that does not
	// move an attribute so), or be sparse over zeros, as Blender writes shape keys, so a reader of
	// targets handles both.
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

	// The level of a mesh's that rays are traced against, as its cook chose it
	// (LodSettings::rayTracingError); the finest for a file that was not cooked.
	std::uint32_t RayTracingLevel(std::size_t mesh) const
	{
		return m_rayTracingLevels.at(mesh);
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

	// A mesh's pose drivers, as its extras give them, each joint and shape found and its poses solved
	// (docs/characters.md, "Correctives driven by the pose"). No shape has two.
	const std::vector<PoseDriver> &PoseDrivers(std::size_t mesh) const
	{
		return m_poseDrivers.at(mesh);
	}

	// The garment a mesh is by its extras, its finest level simulated; null for a mesh that is none.
	const Garment *GarmentOf(std::size_t mesh) const
	{
		return m_garments.at(mesh) ? &*m_garments.at(mesh) : nullptr;
	}

	// The mesh a finished one follows by its extras, a garment that is simulated for it; none for any
	// other mesh.
	std::optional<std::size_t> Follows(std::size_t mesh) const
	{
		return m_follows.at(mesh);
	}

	// Whether some mesh follows this one, which then is simulated and not drawn.
	bool IsFollowed(std::size_t mesh) const
	{
		return std::ranges::find(m_follows, std::optional{mesh}) != m_follows.end();
	}

	// What a mesh's extras make it as a garment, simulated or finished; none for one that is neither.
	std::optional<GarmentMark> GarmentMarkOf(std::size_t mesh) const;

	// What a capsule- node's extras make of its rod; a round limb for one that gives none.
	RodMark RodMarkOf(std::size_t node) const
	{
		const auto found = std::ranges::find(m_rods, node, &std::pair<std::size_t, RodMark>::first);
		return found == m_rods.end() ? RodMark{} : found->second;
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

	// A clip's events and velocity, as its extras give them (Extras.h), and its zooms; none for a clip
	// without them.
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
	std::vector<std::uint32_t> m_rayTracingLevels;
	std::vector<NodeLevelGroup> m_levelGroups;
	std::vector<MeshSets> m_sets;
	std::vector<std::vector<std::string>> m_targetNames;
	std::vector<std::vector<WrinkleRegion>> m_wrinkleRegions;
	std::vector<std::vector<PoseDriver>> m_poseDrivers;
	std::vector<std::optional<Garment>> m_garments;
	std::vector<std::optional<std::size_t>> m_follows;
	std::vector<std::pair<std::size_t, RodMark>> m_rods;
	std::vector<std::string> m_libraryMaterials;
	std::vector<std::optional<MaterialSubsurface>> m_subsurfaces;
	std::vector<ClipMarks> m_clipMarks;
	std::string m_cookKey;
	std::uint64_t m_stamp{0};
};

// How many sets of a kind a mesh has, its prefix TEXCOORD_ or COLOR_: the first n from 0 that none of
// its primitives has an attribute for.
std::size_t SetCount(const fastgltf::Mesh &mesh, std::string_view prefix);

// For each of a mesh's primitives, the first that shares its vertices, itself if no earlier one does.
// Two share them that read the same accessors for every attribute and morph target, so a reader reads
// them once: a cooked file's levels of one source primitive, or a mesh split by material over one set
// of vertices. A normal the renderer or the cook makes is summed over all such primitives' triangles,
// so a cooked and an uncooked file shade alike across the split. Found through a sorted map, so a mesh
// of many primitives costs no more than sorting them.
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
