#pragma once

#include <cstdint>
#include <vector>

namespace Jettison::Render
{
// How a finished frame reaches the display (docs/rendering.md, "Presenting").
enum class Vsync : std::uint8_t
{
	// Each frame waits its turn for the display's refresh: Vulkan's FIFO, which every surface has.
	On,

	// The newest frame at each refresh, those it overtakes never shown: no tearing, and no limit on
	// the frames drawn. Vulkan's MAILBOX.
	Mailbox,

	// Each frame at once, tearing where it lands mid-refresh: Vulkan's IMMEDIATE.
	Off
};

// How the edges of what is drawn are smoothed, chosen as the renderer starts.
enum class Antialiasing : std::uint8_t
{
	// Four samples a pixel of every silhouette, each frame by itself: Vulkan's MSAA.
	Msaa,

	// One sample a pixel, drawn at another place in it each frame and added to what the frames before
	// left there, so what is within a surface, a reflection or a texture's detail, is smoothed as its
	// silhouette is (docs/rendering-effects.md, "Temporal anti-aliasing").
	Temporal
};

// How the renderer presents, and what its window, surface and device allow of it.
struct DisplayState
{
	// Offscreen nothing is presented, and no mode is offered.
	Vsync vsync{Vsync::On};
	std::vector<Vsync> vsyncOffered;

	bool fullscreen{false};
	bool canFullscreen{false};

	Antialiasing antialiasing{Antialiasing::Temporal};

	// The largest heap of the device's own memory, and the budgets held within it, in bytes.
	std::uint64_t deviceMemory{0};
	std::uint64_t geometryBudget{0};
	std::uint64_t textureBudget{0};
};
} // namespace Jettison::Render
