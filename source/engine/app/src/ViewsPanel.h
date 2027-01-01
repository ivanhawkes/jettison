#pragma once

#include <array>
#include <string>
#include <vector>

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
// list; whether anything in it was changed.
bool DrawViewsPanel(ViewList &views, ViewsPanelState &state);

// Inside an ImGui frame. What the colours on the picture mean, over its lower right corner, for what of
// the list is on; nothing where that has no colours to tell of, or the list's key is off.
void DrawViewKeys(const ViewList &views);
} // namespace Jettison::App
