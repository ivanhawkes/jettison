#pragma once

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include <jettison/render/Culling.h>

namespace Jettison::Render
{
// How much of a terrain's plants is drawn (docs/rendering.md, "Plants"): none, for nothing; what a
// kind's file asks for; or High, thicker and further off, for a good card. In the order a screen lists
// them, with their names on the command line and in the settings (--plants, render.plants).
enum class PlantDetail : std::uint8_t
{
	Off,
	On,
	High
};
inline constexpr std::array<std::pair<std::string_view, PlantDetail>, 3> kPlantDetailNames{
    {{"high", PlantDetail::High}, {"on", PlantDetail::On}, {"off", PlantDetail::Off}}};

// How many times a kind's own distance and density each level draws.
struct PlantReach
{
	float distance{0.0f};
	float density{0.0f};
};
PlantReach ReachOf(PlantDetail detail);

// The arithmetic below is assets/shaders/include/plants.glsl and wind.glsl compiled as C++, the source
// the plants' programs run.

// The cells along a side of a kind's workgroup (plants.glsl).
inline constexpr std::uint32_t kPlantPatchCells = 8;
inline constexpr std::uint32_t kPlantPatchPlants = kPlantPatchCells * kPlantPatchCells;

// How many times as broad as its model a plant is drawn at most (plants.glsl).
inline constexpr float kPlantBroadest = 2.5f;

// Which of the ground's material's parameters says what grows on a tile (ground.glsl's kGroundPlants).
inline constexpr std::size_t kGroundPlantsParameter = 19;
inline constexpr std::size_t kGroundKindsParameter = 28;

// The most models a kind has, and levels a model, and parts of a material of its own each.
inline constexpr std::size_t kMostPlantModels = 4;
inline constexpr std::size_t kPlantLevels = 4;
inline constexpr std::size_t kPlantParts = 4;

// A kind's grid over a tile for one of its models: its cells and its clumps along the tile's side,
// whole patches of the one, given the plants of all its models to a square metre, the metres a clump is
// across and the tile's side in metres. It has a cell for each plant of the High level.
struct PlantGrid
{
	std::uint32_t cells{0};
	std::uint32_t clumps{0};
};
PlantGrid PlantGridOf(float density, std::size_t models, float clump, double side);

// What a tile's patches are chosen by, in render space: its corner of least x and z, at the terrain's
// nought; its side; how low and how high its ground is there; how tall its plants are, and how far each
// reaches from its root; how far off the last is drawn; and where each level but the first begins.
struct PlantStand
{
	glm::dvec3 corner{0.0};
	double side{0.0};
	double lowest{0.0};
	double highest{0.0};
	double tall{0.0};
	double reach{0.0};
	double distance{0.0};
	std::span<const float> levels;
};

// A patch of a grid: how near it comes to the camera, in metres, its first cell's place along x, and
// along z in the upper half, and the level its plants are drawn at.
struct SeenPatch
{
	double away{0.0};
	std::uint32_t cells{0};
	std::uint32_t level{0};
};

// The patches of a grid within its distance whose ground and plants may be in the view, row after row.
void SeePatches(
    const PlantGrid &grid, const PlantStand &stand, const Frustum &frustum,
    std::vector<SeenPatch> &seen);

// Whether a patch of a grid has any ground of some biomes, a bit each, by which there are in each of
// its tile's blocks (Geometry::BiomeBlocksOf).
bool PatchHas(
    const PlantGrid &grid, const SeenPatch &patch, std::span<const std::uint16_t> blocks,
    std::uint32_t squares, std::uint32_t biomes);

// Where a cell's plant would stand, as shares of its tile's side; its rank among its kind, by which it
// goes as they thin; and how thick a clump it is in: by its kind's seed, its tile and its cell alone.
struct PlantPlace
{
	glm::vec2 at{0.0f};
	float rank{0.0f};
	float clump{0.0f};
};
std::uint32_t PlantSeed(std::string_view kind, std::size_t model);
PlantPlace PlantPlaceOf(std::uint32_t seed, const PlantGrid &grid, glm::ivec2 tile, glm::uvec2 cell);

// How thick a group stands where a clump is so thick and so much of its kind grows.
float PlantGroup(float clump, float grown);

// The share of a kind left so many metres off, and how much of its size a plant of a rank has there.
float PlantsLeft(float away, float distance, float whole);
float PlantGrowth(float rank, float left);

// How far from the least of its kind's sizes to the most a plant is, by chance, and how many times that
// it has where so much of its kind grows, so thick: by the share of it that is young.
float PlantSizeOf(float chance, float young);
float PlantEdge(float grown, float thick, float young);

// The scene's wind at one moment, in metres a second along x and z: the constants the programs take it
// by, for a camera there. A moment later by the same camera is the last frame's as this frame sees it.
struct GpuWind
{
	glm::vec4 moment{0.0f};
	glm::vec4 way{1.0f, 0.0f, 0.0f, 0.0f};
};
static_assert(sizeof(GpuWind) == 32);
GpuWind WindAt(const glm::dvec2 &velocity, const glm::dvec3 &camera, double seconds);

// The scene's wind, in metres a second along x and z.
// shortcut: the same light breeze in every scene, a scene's own once a game asks for weather.
inline constexpr glm::dvec2 kBreeze{3.2, 1.4};

// The most a gust with its flutter blows, in the wind's own speeds.
inline constexpr double kStrongestGust = 1.2;

// How many times its model's size a plant may stand at most, by its kind's scale and how much its
// patches vary.
float PlantTallest(float scale, float vary);

// How far it carries, along x and z, what gives by a metre to a metre a second, at a place in the
// render space of the camera it is for.
glm::vec2 BlownBy(const GpuWind &wind, const glm::vec2 &place, float own);
} // namespace Jettison::Render
