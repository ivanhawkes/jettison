#pragma once

#include <array>
#include <cstdint>
#include <string_view>
#include <utility>

#include <glm/glm.hpp>

namespace Jettison::Render
{
// How well the light that a haze scatters is drawn (docs/rendering.md, "Light shafts"): none of it, the
// haze by its own light alone; On for every day; and High, a finer grid, for a good card. In the order
// a screen lists them, with their names on the command line and in the settings (--light-shafts,
// render.lightShafts).
enum class LightShafts : std::uint8_t
{
	Off,
	On,
	High
};
inline constexpr std::array<std::pair<std::string_view, LightShafts>, 3> kLightShaftsNames{
    {{"high", LightShafts::High}, {"on", LightShafts::On}, {"off", LightShafts::Off}}};

// The turns a cell's samples go through before the same come again.
inline constexpr std::uint32_t kShaftsTurns = 64;

// The cells of a view's grid across, down and deep; none for none.
glm::uvec3 ShaftCellsOf(LightShafts level);
} // namespace Jettison::Render
