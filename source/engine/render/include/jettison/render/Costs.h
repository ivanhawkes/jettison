#pragma once

#include <entt/entity/entity.hpp>

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <glm/vec3.hpp>

#include <jettison/render/DebugViews.h>

// What the views of cost tell besides their colours (docs/rendering.md, "The views of cost").
namespace Jettison::Render
{
// Why a thing's shadow was drawn again (cost.glsl's kShadowStill and the rest): all that casts one is,
// in every frame.
enum class ShadowDrawn : std::uint32_t
{
	Still = 0,

	// Or bent.
	Moved = 1,
	SunMoved = 2
};

// What the shadows of a thing cost, and of the lamps where the pointer is on it.
struct ShadowCost
{
	// How many of the sun's maps it is drawn into, none where the GPU chose it, which alone knows.
	std::optional<std::uint32_t> maps;
	ShadowDrawn why{ShadowDrawn::Still};
	std::uint32_t lampRays{0};
};

// What a lit program made of its surface before any light, and what of it no real surface has
// (RealSurfaces).
struct SurfaceValues
{
	// As a picture's file has it, from 0 to 1: encoded, and not linear.
	glm::vec3 colour{0.0f};
	float roughness{0.0f};
	float metal{0.0f};
	bool blackerThanCoal{false};
	bool whiterThanSnow{false};
	bool halfMetal{false};
};

// What was at the pointer.
struct CostAtPointer
{
	// Null where the GPU chose the draw, whose model alone is known.
	entt::entity entity{entt::null};

	// The file its model was read from, or the shape it was made as.
	std::string model;

	// The texture the amount is of, by its path; empty for none, or for one the model's own file holds.
	std::string texture;

	// In the view's unit; below 0 where there is nothing to measure. In DebugView::Checker, how many
	// metres a square is across, 0 for no texture; in DebugView::Levels the level it is drawn at, from
	// 0 for the finest.
	float amount{-1.0f};

	// And how many it has, in DebugView::Levels alone.
	std::uint32_t levels{0};

	// Of DebugView::Overdraw's layers, those that are cut out, blended, and particles.
	std::array<std::uint32_t, 3> layers{};

	// In DebugView::ShadowCost.
	std::optional<ShadowCost> shadow{};

	// In DebugView::Albedo, Roughness and Metal.
	std::optional<SurfaceValues> surface{};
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

// All there is in the scene of one model and one material.
struct ThingCost
{
	// The file its model was read from, or the shape it was made as; and the library material it has in
	// place of its model's own, empty for none.
	std::string model;
	std::string material;

	// How many there are, and whose: an entity each, or the holder of those that stand still.
	std::uint64_t count{0};
	std::vector<entt::entity> entities;

	// Its textures each once, whoever else has them too; the triangles of the finest level, of all
	// there are; and the draws of the last frame's view.
	CostTotals costs;
};

// What of the scene's meshes is loaded, in no order, and all of it together, a texture that several
// have counted once. Plants, particles and trees' pictures are in the whole's draws alone.
struct SceneCosts
{
	std::vector<ThingCost> things;
	CostTotals all;
};
} // namespace Jettison::Render
