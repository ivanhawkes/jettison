#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include <jettison/scene/Components.h>

namespace Jettison::Render
{
class Overlay;

// The screens in the world there can be at once, and the most pixels one has a side. Each holds an
// image and an element of the texture table as long as it lasts, 42 MiB with its levels at 3840 x 2160,
// and a document laid out of its own: a cockpit has three to six. 3840 is as wide as a 4K frame that
// one fills, and is for that alone: 2048 is wider than a 1920-pixel frame shows one, in under a third
// of the memory.
inline constexpr std::size_t kMaxScreens = 16;
inline constexpr std::uint32_t kMaxScreenSize = 3840;

// How a picture's luma and colour differences make red, green and blue (docs/video.md, "Colour").
enum class ColourMatrix : std::uint8_t
{
	Bt709,
	Bt601
};

// A picture from elsewhere than an overlay, a film's: 8-bit luma and two colour differences at half its
// size each way (4:2:0), each plane a row of stride bytes after another, held by whoever gave it until
// the frame's screens are drawn.
struct Picture
{
	// The luma's, in pixels; the colour differences' are half, rounded up.
	std::uint32_t width{0};
	std::uint32_t height{0};

	// Luma, blue difference and red difference.
	std::array<const std::uint8_t *, 3> planes{};
	std::array<std::uint32_t, 3> strides{};
	ColourMatrix matrix{ColourMatrix::Bt709};

	// The whole of 0 to 255, not studio range (16 to 235 luma, 16 to 240 colour differences).
	bool fullRange{false};
};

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

	// Rises when the overlay or the picture shows something else than it did; it is drawn again only
	// then.
	std::uint64_t revision{0};

	// A picture under the overlay, fitted to the screen with black bars where its shape differs; none
	// for black.
	const Picture *picture{nullptr};
};
} // namespace Jettison::Render
