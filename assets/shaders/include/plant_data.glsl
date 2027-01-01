// What the CPU gives the plants' programs, and plant_place.comp the ones that draw them, by address
// (Render::PlantRenderer, whose structs these are).

#ifndef JETTISON_PLANT_DATA_GLSL
#define JETTISON_PLANT_DATA_GLSL

#include "plants.glsl"
#include "wind.glsl"

const uint kPlantLevels = 4u;
const uint kPlantParts = 4u;

// The channel of a kind whose place in the cover goes by the biome there (Geometry::TerrainBiome), and that in its list
// of a biome it does not grow in.
const uint kPlantByBiome = 0xFFFFFFFFu;
const uint kPlantNowhere = 0xFu;

// A model of a kind.
struct PlantModel
{
	// x, y: the least and the most of its size; z: how far it leans at most, a metre up; w: how much thinner its kind is
	// between clumps.
	vec4 size;
	// x: how much of the ground's colour its top takes, y: how much light comes through it, z: how far a metre of it is
	// carried by a metre a second, w: how tall it is, in metres.
	vec4 look;
	// x: how far off the last is drawn, y: the share of its kind that stands near, z: how far from its root it reaches.
	vec4 reach;
	// x: its kind's seed, y: its cells along a tile's side, z: its clumps along one, w: its kind's channel of the cover, or
	// kPlantByBiome.
	uvec4 grid;
	// A dry one's colour, and the share of them.
	vec4 dry;
	// x: how much patches of it differ, y: 1 where it stands in groups with none between, z: the share of it
	// that is young.
	vec4 vary;
	// x: the patches' seed, y: how many are along a tile's side; z, w: its kind's channel in each biome, four bits each.
	uvec4 field;
	// By level, then part, x: indices, none for a part it does not have, y: the first.
	uvec4 parts[kPlantLevels * kPlantParts];
};

struct PlantTile
{
	// xyz: its corner of least x and z in render space, at the terrain's nought; w: its side in metres.
	vec4 corner;
	// x, y: its row and column over the whole terrain; z: its ground's material's offset; w: its squares along a side.
	ivec4 place;
};

struct PlantPatch
{
	uint tile;
	uint model;
	// Its first cell's place along x, and along z in the upper half.
	uint cells;
	uint level;
};

struct PlantInstance
{
	// Its root, in render space, and its size.
	vec4 root;
	// Its turn, over a whole one, and how much light from all round reaches the ground there, as two unorm16.
	uint turn;
	// How far a metre up it leans along x and z, as two snorm16.
	uint lean;
	// The ground's colour there or its own dry one, the root of each, and how much of it the plant takes, as unorm8: up
	// to a half by its kind's tint, past that all of it.
	uint colour;
	// The ground's normal's x and z, how much broader it is than its model over kPlantBroadest, and how far it has gone
	// over to the ground's look, as snorm8.
	uint ground;
};

struct PlantCommand
{
	uint indexCount;
	uint instanceCount;
	uint firstIndex;
	int vertexOffset;
	uint firstInstance;
};

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer PlantModels
{
	PlantModel at[];
};
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer PlantTiles
{
	PlantTile at[];
};
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer PlantPatches
{
	PlantPatch at[];
};
#ifndef PLANTS_PLACED
#define PLANTS_PLACED readonly
#endif
layout(buffer_reference, std430, buffer_reference_align = 16) PLANTS_PLACED buffer PlantInstances
{
	PlantInstance at[];
};
layout(buffer_reference, std430, buffer_reference_align = 4) PLANTS_PLACED buffer PlantCommands
{
	PlantCommand at[];
};

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer PlantFrame
{
	// How far the camera moved over the last frame, in metres.
	vec4 moved;
	PlantModels models;
	PlantTiles tiles;
	PlantPatches patches;
	PlantInstances instances;
	PlantCommands commands;
};

#endif
