#pragma once

#include <glm/vec2.hpp>

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <jettison/render/Costs.h>
#include <jettison/render/DebugViews.h>

namespace Jettison::App
{
class ViewList;

// What the Views panel keeps between frames: the name being typed for a set, and what the last one
// used left out.
struct ViewsPanelState
{
	std::array<char, 32> setName{};
	std::vector<std::string> said;
};

// Inside an ImGui frame. The Views panel (docs/rendering.md, "The debug views"), which has all of the
// list, and under the view of what textures have been wanted, those; whether anything in it was
// changed.
bool DrawViewsPanel(
    ViewList &views, ViewsPanelState &state, std::span<const Render::TextureUse> textures = {});

// The lines of a list of textures larger than this run has wanted, at most so many, after one with what
// they would save together (docs/rendering.md, "The views of cost").
std::vector<std::string> DescribeWaste(std::span<const Render::TextureUse> textures, std::size_t most);

// What was found at the pointer, in the view's words, with the name of whose it is where it has one.
std::string DescribeCostAt(
    const Render::DebugViewInfo &view, const Render::CostAtPointer &at,
    const std::optional<std::string> &name);

// Inside an ImGui frame. Where over the window the pointer is, each from 0 to 1; nothing where it is
// not over it, and the middle where there is none: in a run without one, or while the game has it.
std::optional<glm::vec2> PointerShare(bool without);

// Inside an ImGui frame. What the colours on the picture mean, at its foot, in the right corner or,
// while the panels are shown, at the left of those that are there, for what of the list is on, with
// what is at the pointer; nothing where that has no colours to tell of, or the list's key is off. What
// a way of drawing warns of is along the top of the screen, whether or not the key is off.
void DrawViewKeys(const ViewList &views, const std::string &atPointer = {}, bool besidePanels = false);
} // namespace Jettison::App
