#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/geometry/Cook.h>
#include <jettison/geometry/GltfFile.h>
#include <jettison/geometry/Meshlets.h>

namespace Jettison::Cook
{
// How an image becomes KTX 2, as scripts/import-planet-textures.sh's `ktx create` line has it: Basis
// Universal UASTC, rate-distortion optimised, supercompressed by zstd, mipmapped.
struct TextureSettings
{
	// UASTC's level, the `--uastc-quality` of the import script, which is libktx's default.
	static constexpr std::uint32_t kDefaultQuality = 2;

	// KTX_PACK_UASTC_MAX_LEVEL.
	static constexpr std::uint32_t kMaxQuality = 4;

	static constexpr std::uint32_t kDefaultZstdLevel = 19;

	// zstd's own range.
	static constexpr std::uint32_t kMaxZstdLevel = 22;

	// 0 (fastest) to kMaxQuality (slowest).
	std::uint32_t quality{kDefaultQuality};

	// Rate-distortion optimisation: a file zstd compresses smaller, for a little quality.
	bool rdo{true};

	// 1 to kMaxZstdLevel.
	std::uint32_t zstdLevel{kDefaultZstdLevel};

	// A full chain of levels down to 1x1, each a box filter of the one above it.
	bool mipmaps{true};

	// Of a colour texture whose alpha cuts a shape out, its material's alphaTest cutoff, 0 to 1: each
	// level's alpha is scaled for as much of it to pass as of the first's, or leaves would thin out as
	// they shrink. 0 leaves the alpha.
	float cutoff{0.0f};
};

// The joints whose paths through a model's clips give their foot contacts and speed
// (Animation::FindStride), by name: Blender's own names for them unless the settings give others.
struct FeetSettings
{
	static constexpr std::string_view kDefaultLeft = "foot.L";

	static constexpr std::string_view kDefaultRight = "foot.R";

	std::string left{kDefaultLeft};
	std::string right{kDefaultRight};
};

// What a source is cooked with: the engine's defaults, then the game's cook.yaml at the source root,
// then the source's own settings file beside it (big-ship.gltf.yaml), each a patch over those before
// it (Serialise::YamlArchive::ReadLayered), so one reader and its errors serve all three:
//
//   version: 1
//   lod: {maxLevels: 3, reduction: 0.5, maxError: 0.02, rayTracingError: 0.01}
//   meshlets: {maxVertices: 128, maxTriangles: 128, leaves: false}
//   textures: {quality: 2, rdo: true, zstdLevel: 19, mipmaps: true, cutoff: 0}
//   uvSets: [unique, trim]
//   colorSets: [base]
//   feet: {left: foot.L, right: foot.R}
//   tree: false
struct Settings
{
	Geometry::LodSettings lod;
	Geometry::MeshletSettings meshlets;
	TextureSettings textures;

	// The roles of a model's texture coordinate sets and of its colour sets, in set order, at most
	// Geometry::kMaxVertexSets of each, none repeated (Geometry::SetRoles): a mesh with more than one
	// set of a kind needs them, and one with a single set and none named reads it by the kind's
	// default role.
	std::vector<std::string> uvSets;
	std::vector<std::string> colorSets;
	FeetSettings feet;

	// Whether the model is a tree of parts, cooked as Geometry::WriteTree has it.
	bool tree{false};
};

// A layer's name, which its errors and the cook key carry, and its text.
struct SettingsLayer
{
	std::string name;
	std::string text;
};

// The engine's defaults as text, the first layer of every source's settings.
SettingsLayer DefaultSettingsLayer();

// The settings the layers give. Throws std::runtime_error naming the layer for a key it does not know,
// a value of the wrong kind, or a value out of range: the first layer whose patch puts one out of
// range is the one named.
Settings ReadSettings(std::span<const SettingsLayer> layers);
} // namespace Jettison::Cook
