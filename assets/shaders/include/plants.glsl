// Where a terrain's plants stand (docs/terrain.md, "Plants"): the arithmetic of plant_place.comp, which the render
// suite runs too (render/Plants.h). A kind's plants are on a grid of its own over a tile, one a cell, and all that
// is by chance of one, its place in the cell among it, comes by whole numbers from the kind, the tile and the cell:
// the same in every run and on every machine, whatever else is drawn.
//
// It is written in the subset of GLSL that GLM also compiles as C++, as post.glsl is.

#ifndef JETTISON_PLANTS_GLSL
#define JETTISON_PLANTS_GLSL

// A patch is so many cells a side, and has a workgroup (Render::PlantPatch).
const uint kPlantPatchCells = 8u;
const uint kPlantPatchPlants = kPlantPatchCells * kPlantPatchCells;

// The share of a kind's distance within which all of it stands, and from which it thins out, to none at the whole.
const float kPlantsWhole = 0.15f;

// How much of a kind's rank a plant takes to shrink away over, as it thins.
const float kPlantShrink = 0.25f;

// How many times as broad those left are at most, for the ones gone from between them.
const float kPlantBroadest = 2.5f;

// How much lower a plant is where its kind is thinnest between clumps, by how strong its clumps are.
const float kPlantBetween = 0.4f;

// How much a clump's noise is spread for a group, since most of it is near its middle, and how much of it a group's edge
// goes over.
const float kPlantClumpSpread = 1.5f;
const float kPlantGroupEdge = 0.2f;

// How much taller a plant is on the edge of where its kind grows, half of it there.
const float kPlantEdge = 0.3f;

// How much lower one of a kind all young is where that thins out to none.
const float kPlantYoungEdge = 0.5f;

uint PlantHash(uint value)
{
	uint state = value * 747796405u + 2891336453u;
	uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
	return (word >> 22u) ^ word;
}

// Of a kind's seed and a whole place on the ground, a cell's or a clump's, below nought behind its origin.
uint PlantHashOf(uint seed, int row, int column)
{
	return PlantHash(PlantHash(seed ^ uint(row)) ^ uint(column));
}

// From nought to under one, a different one for each use of a cell's hash.
float PlantChance(uint hash, uint use)
{
	return float(PlantHash(hash + use) >> 16u) / 65536.0f;
}

// How thick a clump a place is in, from nought to one, by its place in clumps over the whole terrain: the tile's
// first clump and how far from it. A tile has whole ones, so they run on into the next.
float PlantClump(uint seed, int row, int column, vec2 from)
{
	float right = floor(from.x);
	float below = floor(from.y);
	float across = from.x - right;
	float down = from.y - below;
	across = across * across * (3.0f - 2.0f * across);
	down = down * down * (3.0f - 2.0f * down);
	int left = column + int(right);
	int top = row + int(below);
	return mix(
	    mix(PlantChance(PlantHashOf(seed, top, left), 0u),
	        PlantChance(PlantHashOf(seed, top, left + 1), 0u), across),
	    mix(PlantChance(PlantHashOf(seed, top + 1, left), 0u),
	        PlantChance(PlantHashOf(seed, top + 1, left + 1), 0u), across),
	    down);
}

// How thick a group stands at a place, from nought to one, where its kind is grouped: on the thickest of its clumps, as
// much of the ground as it grows on there.
float PlantGroup(float clump, float grown)
{
	float even = clamp(0.5f + (clump - 0.5f) * kPlantClumpSpread, 0.0f, 1.0f);
	return clamp((even - (1.0f - grown)) / kPlantGroupEdge, 0.0f, 1.0f);
}

// The share of a kind's plants that stand so many metres off, of one drawn so far, near whom a share of whole do.
float PlantsLeft(float away, float distance, float whole)
{
	float gone = clamp((away / distance - kPlantsWhole) / (1.0f - kPlantsWhole), 0.0f, 1.0f);
	return whole * (1.0f - gone) * (1.0f - gone) * (1.0f - gone);
}

// How much of its size a plant has, by its rank among its kind, from nought to one, and the share left there: it goes
// down into the ground as its turn comes.
float PlantGrowth(float rank, float left)
{
	return clamp((left * (1.0f + kPlantShrink) - rank) / kPlantShrink, 0.0f, 1.0f);
}

// How far from the least of its kind's sizes to the most a plant is, by chance: as often one as another, or where its
// kind is young most of them small.
float PlantSizeOf(float chance, float young)
{
	return mix(chance, chance * chance * chance, young);
}

// How many times its size a plant has by how much of its kind grows where it stands, and how thick that is, a group's from
// its edge: taller on the edge, or where its kind is young the lower the thinner.
float PlantEdge(float grown, float thick, float young)
{
	return 1.0f + mix(kPlantEdge * 4.0f * grown * (1.0f - grown), -kPlantYoungEdge * (1.0f - thick), young);
}

// How many times as broad as its model one is where a share is left of the whole.
float PlantBreadth(float left, float whole)
{
	return min(sqrt(whole / max(left, 1.0e-4f)), kPlantBroadest);
}

#endif
