#pragma once

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

namespace Jettison::Scene
{
struct MaskComponent;
}

namespace Jettison::Render
{
// The post chain's CPU half (docs/rendering-effects.md, "Post-processing", "Masks" and "Outlines"): the
// stencil bits a draw lays down, an object's ID, the outlines a frame draws, and the bloom levels'
// sizes. Nothing here touches the device. The passes' arithmetic is post.glsl, which the render suite
// compiles as C++.

// The depth target's stencil, a byte a pixel, written by every opaque draw. Bits 0 to 2 are the
// engine's, 3 to 7 the game's (Scene::MaskComponent).
inline constexpr std::uint8_t kStencilCockpit = 1u << 0;
inline constexpr std::uint8_t kStencilOutlined = 1u << 1;
inline constexpr std::uint8_t kStencilUnprocessed = 1u << 2;
inline constexpr std::uint8_t kStencilEngineBits = 0x07;
inline constexpr std::uint32_t kStencilGameShift = 3;

// A draw's stencil byte, from the mask over it (null for none) and whether it is outlined.
std::uint8_t StencilBits(const Scene::MaskComponent *mask, bool outlined);

// The most outlines a frame draws, and the most draws whose IDs it tells apart; a draw past it has
// ID 0, as the sky does.
inline constexpr std::uint32_t kMaxOutlines = 255;
inline constexpr std::uint32_t kMaxObjectIds = 65535;

// A draw's object ID as its instance carries it and the depth prepass writes it (post.glsl's
// ObjectOutline): its index plus one in the low sixteen bits, and its outline's index plus one in the
// eight above.
std::uint32_t ObjectId(std::uint32_t draw, std::uint32_t outline);

// One entry of the frame's outlines, std430: post.frag's Outline.
struct GpuOutline
{
	// rgb: linear colour, a: intensity.
	glm::vec4 color{0.0f};

	// x: 0 for the selected's line, 1 for the targeted's glow; y: the glow's width in pixels; z: how
	// far before the camera the shape is, in metres; w: how many frames of history it may keep.
	glm::vec4 style{0.0f};

	// From where the shape is now, in render space, to where it was last frame, in the last frame's.
	glm::mat4 lastFromNow{1.0f};
};
static_assert(sizeof(GpuOutline) == 96);
static_assert(offsetof(GpuOutline, lastFromNow) == 32);

// The bloom chain's levels below the frame, and the jump flood's steps, as post.glsl has them.
inline constexpr std::uint32_t kBloomLevels = 5;
inline constexpr std::uint32_t kFloodSteps = 5;

// The side in pixels of the tiles depth of field's near field is found by, as post.glsl has it.
inline constexpr std::uint32_t kLensTile = 16;

// The side, in half-size pixels, of the tiles motion blur finds what passes by, for a frame of this
// height, as post.glsl has it.
std::uint32_t SweepTile(std::uint32_t height);

// The bloom chain's levels below a frame of this size, each half the one above, rounded down and
// never under a pixel.
std::vector<glm::uvec2> BloomExtents(glm::uvec2 frame);

// post.glsl, as the renderer runs it on the CPU.
namespace Post
{
int FloodStride(int step);

// Whether a lens is one a real camera has (Scene::kLeastFNumber and the rest), which the depth of
// field draws: an f-number, a focus in metres and the focal length the projection's vertical scale
// gives. The renderer draws no depth of field for another. A focus past Scene::kFarthestFocus is
// taken, and DofLens draws it, as that one.
bool LensSupported(float fNumber, float focus, float verticalScale);
} // namespace Post
} // namespace Jettison::Render
