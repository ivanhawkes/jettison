#pragma once

#include <cstddef>
#include <cstdint>

#include <jettison/scene/Components.h>

namespace Jettison::Render
{
class Overlay;

// The screens in the world there can be at once, and the most pixels one has a side. Each holds an
// image and an element of the texture table as long as it lasts, 22 MiB with its levels at the most,
// and a document laid out of its own: a cockpit has three to six, and 2048 is wider than a 1920-pixel
// frame shows one filling it.
inline constexpr std::size_t kMaxScreens = 16;
inline constexpr std::uint32_t kMaxScreenSize = 2048;

// A screen in the world (docs/rendering.md, "A screen in the world"), as whoever fills it gives it to
// the renderer each frame. One no longer given is gone, and what still names it shows it off.
struct ScreenSource
{
	Scene::ScreenHandle screen;

	// In pixels, the same as long as the screen lasts.
	std::uint32_t width{0};
	std::uint32_t height{0};

	// What it shows, over black.
	const Overlay *overlay{nullptr};

	// Rises when the overlay draws something else than it did; it is drawn again only then.
	std::uint64_t revision{0};
};
} // namespace Jettison::Render
