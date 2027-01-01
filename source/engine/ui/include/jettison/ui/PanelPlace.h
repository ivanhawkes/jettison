#pragma once

#include <optional>

#include <glm/vec2.hpp>

namespace Jettison::Ui
{
// A place on the frame, in pixels from its top left.
struct FrameBox
{
	float left{0.0f};
	float top{0.0f};
	float width{0.0f};
	float height{0.0f};

	bool operator==(const FrameBox &) const = default;
};

// The least side of a panel, in density-independent pixels: enough to take hold of again.
inline constexpr float kLeastPanelSide = 32.0f;

// Where the player has a panel of the HUD (docs/ui.md, "Panels on the HUD").
struct PanelPlace
{
	// How far across and down the room that is left beside it in where panels may stand, 0 at the left
	// or the top and 1 at the right or the bottom: so one at an edge is at that edge, and every one is
	// whole on the screen, at any size of either. None for where its document has it.
	std::optional<glm::vec2> at;

	// In density-independent pixels, so that it grows with the interface; none for its document's.
	std::optional<glm::vec2> size;
	bool hidden{false};

	bool operator==(const PanelPlace &) const = default;
};

// PanelPlace::at for a box, brought into the room where it is out of it.
glm::vec2 PlaceIn(const FrameBox &box, const FrameBox &room);

// The box of that size at the place, on whole pixels, so that its text is as sharp wherever it is. One
// larger than the room stands at the room's left or top.
FrameBox BoxAt(const glm::vec2 &at, const glm::vec2 &size, const FrameBox &room);
} // namespace Jettison::Ui
