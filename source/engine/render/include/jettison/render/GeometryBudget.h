#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace Jettison::Render
{
// What geometry holds on the device unless the renderer is given another budget
// (RendererOptions::geometryBudget), as measured on the RTX 5060 Ti (docs/rendering.md, "The geometry
// budget").
inline constexpr std::uint64_t kDefaultGeometryBudget = std::uint64_t{1} << 30;

// The meshlet page pool's part of the budget, as a divisor: an eighth, 128 MiB of the default, about
// the 1,024 slots the pool had before the budget sized it.
inline constexpr std::uint64_t kMeshletPoolShare = 8;

// A model's indexed levels as the geometry budget sees them (docs/rendering.md, "The geometry
// budget"), counted from the coarsest: a model with n of its levels on the device has its coarsest n.
struct LevelUse
{
	// The bytes its buffers take with its coarsest n levels loaded, at n - 1: one entry a level, never
	// fewer as n grows.
	std::vector<std::uint64_t> bytes;
	std::uint32_t loaded{1};

	// How many of its coarsest levels the frame's draws wanted, and the last frame any draw wanted it.
	std::uint32_t wanted{0};
	std::uint64_t lastWant{0};

	// Its levels cannot change under this plan, as a texture's with a read in flight or one that
	// failed cannot: the plan neither takes them nor gives it more, and counts its bytes as they are.
	bool fixed{false};
};

// Which models a plan serves first and which give way first, once the levels nobody wanted have.
enum class LevelOrder : std::uint8_t
{
	// The geometry budget's: the fewest loaded served first, the most loaded giving way first.
	FewestLoaded,

	// The texture budget's (docs/rendering.md, "The texture budget"): the furthest short of its want
	// served first, which is the draw with the most pixels a texel, and the least short giving way
	// first; each tie by the geometry budget's order.
	MostShort,
};

// The levels each model is to have, and whether more were loaded or are still to load.
struct LevelPlan
{
	std::vector<std::uint32_t> loaded;
	bool busy{false};
};

// Plans the models' levels for the budget, given what geometry holds now, every level loaded
// included, and the frame the wants are of. A model wanted at that frame finer than it has loads one
// level more, in the order's turn (the fewest loaded first for FewestLoaded), while the budget holds:
// so every model is drawn at a level as near its want as its neighbours' before any is finer than it.
// Room is made by unloading the finer levels a model was not wanted at that frame, down to its
// coarsest, the least recently wanted first, but only where that makes enough room for the level: none
// is unloaded for a level that still would not fit. Over the budget, levels nobody wanted that frame
// are unloaded until it holds, and then, where that is not enough, the wanted ones, a level at a time
// in the order's turn (from the model with the most loaded for FewestLoaded). A model's coarsest level
// is never unloaded, nor a fixed model's any. Busy when a level was loaded, as its draws may want the
// next.
LevelPlan PlanLevels(
    std::span<const LevelUse> models, std::uint64_t budget, std::uint64_t used, std::uint64_t frame,
    LevelOrder order = LevelOrder::FewestLoaded);
} // namespace Jettison::Render
