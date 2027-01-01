#pragma once

#include <entt/entity/entity.hpp>

#include <cstdint>
#include <string>

// What the views of cost tell besides their colours (docs/rendering.md, "The views of cost").
namespace Jettison::Render
{
// What was at the pointer.
struct CostAtPointer
{
	// Null where the GPU chose the draw, whose model alone is known.
	entt::entity entity{entt::null};

	// The file its model was read from, or the shape it was made as.
	std::string model;

	// The texture the amount is of, by its path; empty for none, or for one the model's own file holds.
	std::string texture;

	// In the view's unit; below 0 where there is nothing to measure.
	float amount{-1.0f};
};

// A texture of a file, and what of it this run has wanted.
struct TextureUse
{
	std::string path;
	std::uint32_t width{0};
	std::uint32_t height{0};

	// All of it on the device.
	std::uint64_t bytes{0};

	// How many times its width could be halved before anything that has been drawn of it would show it,
	// and the bytes that would be less. Each want is taken for a little finer than it is, so what is
	// said to be waste is.
	std::uint32_t neverWanted{0};
	std::uint64_t saved{0};
};
} // namespace Jettison::Render
