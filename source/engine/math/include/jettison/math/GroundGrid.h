#pragma once

#include <glm/vec3.hpp>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace Jettison::Math
{
// The highest ground anywhere under a cell of a GroundGrid: its height on the grid's +Y, and its normal
// there, in the grid's axes; a normal of zero for none within the grid's reach.
struct GroundCell
{
	float height{0.0f};
	glm::vec3 normal{0.0f};

	bool operator==(const GroundCell &) const = default;
};

// The ground about a character, as cells of a grid in its axes, centred on its origin: physics finds it
// (Physics::CharacterGround) and animation stands feet on it (Animation::PoseTargetsComponent). Neutral
// of both, so neither module needs the other. cells holds rows of columns, columns along +X and rows
// along +Z, from the lowest of each; empty for no grid.
struct GroundGrid
{
	std::uint32_t columns{0};
	std::uint32_t rows{0};

	// A cell's side, in metres.
	float spacing{0.0f};
	std::vector<GroundCell> cells;

	bool operator==(const GroundGrid &) const = default;

	// The middle of a column's or a row's cells, of count, on its axis.
	float Centre(std::uint32_t index, std::uint32_t count) const
	{
		return (static_cast<float>(index) - (static_cast<float>(count) - 1.0f) * 0.5f) * spacing;
	}

	const GroundCell &At(std::uint32_t column, std::uint32_t row) const
	{
		return cells[(static_cast<std::size_t>(row) * columns) + column];
	}
};
} // namespace Jettison::Math
