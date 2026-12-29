#include <jettison/render/LightShafts.h>

namespace Jettison::Render
{
namespace
{
// Wronski's for 720p, a cell 16 pixels broad at 1440p.
constexpr glm::uvec3 kEverydayCells{160, 90, 64};

// Three cells for each two of a side, and two for each one away: 4.5 times as many.
constexpr glm::uvec3 kFineCells{240, 135, 128};
} // namespace


glm::uvec3 ShaftCellsOf(LightShafts level)
{
	switch (level)
	{
		case LightShafts::Off: return glm::uvec3{0};
		case LightShafts::On: return kEverydayCells;
		case LightShafts::High: return kFineCells;
	}
	return glm::uvec3{0};
}
} // namespace Jettison::Render
