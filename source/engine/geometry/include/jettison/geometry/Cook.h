#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/geometry/GltfFile.h>

namespace Jettison::Geometry
{
// How a model's meshes are given levels of detail.
struct LodSettings
{
	// Five levels halving each time take the coarsest to a sixteenth of the finest's triangles.
	static constexpr std::uint32_t kDefaultMaxLevels = 5;

	static constexpr float kDefaultReduction = 0.5f;

	// Five percent of the mesh's extent: past it a level no longer looks like the mesh at any
	// distance it would be chosen at.
	static constexpr float kDefaultMaxError = 0.05f;

	// A ten-thousandth of the mesh's extent, 3 mm of a mesh 30 m long: a shadow's hard edge shows the
	// shape of the level traced, and grazing light stretches what that is out by many times over.
	static constexpr float kDefaultRayTracingError = 0.0001f;

	// The most levels a mesh is given, its finest included; at least 1.
	std::uint32_t maxLevels{kDefaultMaxLevels};

	// A level's target triangles as a share of the level before it's, in (0, 1).
	float reduction{kDefaultReduction};

	// The most a level's surface may stray from the finest's, as a share of the mesh's extent: a
	// level that cannot reach its target within it stops short of it.
	float maxError{kDefaultMaxError};

	// The most the level rays are traced against may stray so: the coarsest level within it is the
	// mesh's ray-tracing level (GltfFile::RayTracingLevel).
	float rayTracingError{kDefaultRayTracingError};
};

// Whether CookModel takes them: maxLevels at least 1, reduction within (0, 1), maxError and
// rayTracingError at least 0.
bool IsValid(const LodSettings &settings);

// The roles a model's texture coordinate sets play, and its colour sets, in set order (TEXCOORD_0 and
// COLOR_0 first), from its cook settings (uvSets, colorSets), and the name of the settings file that
// gives them, which a refusal names. A mesh takes the first as many as it has.
struct SetRoles
{
	std::vector<std::string> texCoords;
	std::vector<std::string> colors;
	std::string settingsName;
};

// The library material a glTF material binds by its name (docs/rendering.md, "The material
// library"): its virtual path, which the cooked GLB's material extras carry (GltfFile::
// LibraryMaterial), and the roles it reads, each texture's uv role (empty for the default) and its
// vertexColor role (empty for the default), which the cook checks against each primitive it is on;
// and its normal map's uv role, none where it has no normal map, the set a primitive's tangents are
// made on where it has none of its own; and whether it is skin that lets light through, its skin
// parameter's weight above 0, whose meshes the cook bakes the thickness of (J105).
struct LibraryMaterial
{
	std::string path;
	std::vector<std::string> texCoordRoles;
	std::string colorRole;
	std::optional<std::string> normalRole;
	bool thickness{false};
};

// Runs body once for each index in [0, count) on whatever threads it has, returning once each has run
// and rethrowing an exception a body threw. The cook tool's is its thread budget, shared between its
// sources and each source's morph targets.
using ParallelFor =
    std::function<void(std::size_t count, const std::function<void(std::size_t index)> &body)>;

// The engine's cooked GLB for a model (docs/rendering.md, "The cooked model"): every mesh with its
// normals, its tangents by MikkTSpace where it has normals and no tangents, on the texture coordinate
// set its normal map reads (LibraryMaterial::normalRole, or else the glTF's normal texture's set),
// its vertices in vertex-cache and fetch order, its levels of detail as runs of primitives, its
// attributes quantised (KHR_mesh_quantization), each texture coordinate set to 16 bits over its own
// range across the mesh, and its vertex and index views compressed (EXT_meshopt_compression); its morph
// targets' positions, normals and tangents remapped with the vertices, read whole where the source's
// are sparse, on every level, with tangent deltas by MikkTSpace for a target with none where the mesh
// has tangents, and its weights and target names (GltfFile::TargetNames) kept, but that a wrinkle
// region's own channel (kWrinkleShapePrefix) and a control (kControlShapePrefix) keep none of their
// deltas, each target zeros with no view;
// for a mesh any of whose primitives' library material lets light through skin (LibraryMaterial::
// thickness), the thickness behind each vertex of every primitive (BakeThickness), as one more colour
// set, its role kThicknessRole;
// its wrinkle regions and its pose drivers (GltfFile::WrinkleRegions, PoseDrivers) kept; each clip's
// events and velocity
// (GltfFile::Marks) kept, or clips' in their place; its sets by role, each
// texture coordinate set with its range (GltfFile::Sets); the nodes, skins, clips, materials, textures
// and images kept as they are, but that a collision- node (kCollisionNodePrefix) draws nothing, its
// mesh baked into the collision file instead, and a mesh only such nodes name is left out. cookKey is
// written into the default scene's extras, read back by GltfFile::CookKey.
//
// A group of nodes that are authored levels of detail (FindLevelGroups) has each node's mesh cooked as
// one level, not simplified, and each level's error measured against the finest: the furthest any
// vertex of either mesh lies from the other's triangles, at rest, raised to the finer level's where it
// is less. The groups, with their errors, are written into the default scene's extras, read back by
// GltfFile::LevelGroups.
//
// clips, when given, has one ClipMarks for each of the source's clips, in its order, written as that
// clip's in place of the source's own.
//
// library, when given, has one LibraryMaterial for each of the source's materials, in its order,
// whose path is written into that material's extras.
//
// ktxImages, when given, has one KTX 2 file for each of the source's images, in its order, stored in
// their place as image/ktx2, and every texture then names its image through KHR_texture_basisu (used
// and required) with no fallback; without them the images are copied as they are.
//
// parallelFor, when given, makes the morph targets' tangent deltas, each target's apart, so the bytes
// are the same on any number of threads; without it they are made one after another.
//
// The same source, settings, key and images give the same bytes. Throws std::runtime_error naming the
// source for what it cannot cook: a primitive that is not triangles, a model
// with no scene, an image that is not embedded and not replaced, ktxImages not one for each image,
// settings out of range, a level group FindLevelGroups refuses, a level of one with no triangles, clips
// not one for each clip, primitives whose vertices, read apart where they share them, pass
// kMaxReadVertices, and what GltfFile::Parse would refuse to read of what it cooks to. And, naming the
// settings file: a mesh with more than kMaxVertexSets sets of a kind, or more than one and fewer roles
// than sets; a material whose texture reads a set its primitive lacks; a texture coordinate that is not
// finite, or a set whose range a float cannot hold. And, naming the library material: library not one
// for each material, or a library material on a primitive that reads a role its mesh does not name or
// whose set the primitive lacks (a default role either lacks is read as nothing, as the renderer does).
std::vector<std::byte> CookModel(
    const GltfFile &source, const LodSettings &settings, std::string_view cookKey,
    std::span<const std::vector<std::byte>> ktxImages = {}, const SetRoles &roles = {},
    std::span<const LibraryMaterial> library = {}, std::span<const ClipMarks> clips = {},
    const ParallelFor &parallelFor = {});
} // namespace Jettison::Geometry
