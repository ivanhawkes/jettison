#pragma once

#include <functional>
#include <span>
#include <string>
#include <vector>

#include <jettison/render/DebugViews.h>

namespace Jettison::Render
{
class DebugDraw;
}

namespace Jettison::App
{
// A number that whoever looks may set for an overlay, in the Views panel or by the console's
// "view set".
struct ViewSetting
{
	// One word, for the console.
	std::string name;

	// As the panel has it.
	std::string title;
	float value{0.0f};
	float least{0.0f};
	float most{1.0f};
};

// Lines laid over the picture, which any number of may be on together (docs/rendering.md, "The debug
// views"). The engine's and a game's (Shell::AddOverlay) are in the one list, App::ViewList.
struct ViewOverlay
{
	// What the console and a run's option take: letters, digits and hyphens, no view's and no other
	// overlay's.
	std::string name;

	// As the Views panel has it, for an artist who has read no document.
	std::string title;
	std::string shows;

	// What the colours mean, whose texts outlive the overlay.
	std::vector<Render::ViewColour> key;
	std::vector<ViewSetting> settings;

	// Why this run cannot have it, asked each time it is shown or turned on; empty when it can. None
	// for one that always can.
	std::function<std::string()> missing;

	// Called in the presentation phase of each frame it is on, with its settings as they stand.
	std::function<void(Render::DebugDraw &, std::span<const ViewSetting>)> draw;

	// Of a way of drawing, by which the picture is wrong on purpose, what is said of that on the screen
	// for as long as it is on. None for what is only laid over the picture.
	std::function<std::string()> warns{};
};
} // namespace Jettison::App
