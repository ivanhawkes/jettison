#pragma once

#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <glm/mat3x3.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <jettison/geometry/GltfBuilder.h>

#include "Roads.h"

namespace Jettison::Cook
{
// What a road has besides its ground (docs/terrain.md, "Bridges, and what stands beside a road"): the
// bridges it goes over, and the models that stand in rows along it. Each kind is a file of its own,
// that a road's nodes name.
inline constexpr std::string_view kBridgesDirectory = "defs/bridges/";
inline constexpr std::string_view kRoadsideDirectory = "defs/roadside/";

// A corner of a bridge's cross-section, in metres: out from the road's edge, below nought under the
// road, and up from its surface there.
struct BridgeCorner
{
	double out{0.0};
	double up{0.0};
};

// A bridge is either built along the road or a model of the game's own.
struct BridgeSource
{
	// Its file, for what is said of it.
	std::string path;

	// The library material of all but the road on it, and the outline of its right side: from the
	// road's edge, up, out, down and under it. The left is the same, and the two are joined beneath.
	std::string material;
	std::vector<BridgeCorner> outline;

	// In place of those: its origin where the bridge begins, and its -Z towards the other end, level.
	std::string model;
};

// A model set again and again beside a road, its +X away from it.
struct RowSource
{
	std::string path;
	std::string model;

	// In metres: from the road's edge to its origin, and from one to the next, which is fitted so that
	// a row is of whole ones.
	double out{1.0};
	double every{10.0};

	// Pieces that run on from one to the next, as a kerb's do: each from end to end of its share of the
	// way, climbing as that does. Others stand upright.
	bool joined{false};
	bool solid{true};
};

// Throw std::runtime_error naming the path for text that is not one, or a value out of range.
BridgeSource ReadBridge(std::string_view text, const std::string &path);
RowSource ReadRow(std::string_view text, const std::string &path);

// What a bridge is laid of, by names in the library, and the metres a repeat of each covers. A strip
// has its texture once over the road's width.
struct DeckMaterials
{
	std::string road;
	double roadRepeat{1.0};
	bool strip{false};
	std::string rest;
	double restRepeat{1.0};
};

// A bridge's shape, from its origin, where the road's middle line comes onto it: the road on it, and
// then the rest.
struct Deck
{
	glm::dvec3 origin{0.0};
	std::vector<Geometry::ModelPart> parts;
};

// Built along the places of one bridge of a road. Its road is the ground's own at its ends, and rises a
// hair above it within a metre, since the ground goes on a little way under it. Throws
// std::runtime_error naming the bridge for an outline that crosses itself, or is wider under the road
// than half of it.
Deck DeckOf(
    std::span<const RoadStation> way, const BridgeSource &bridge, const DeckMaterials &materials);

// Where a model stands, and which way its axes are.
struct Standing
{
	glm::dvec3 place{0.0};
	glm::dmat3 turn{1.0};
};

// A row along a run of a road, on its right or its left, on the ground there, where there is any.
std::vector<Standing> RowOf(
    std::span<const RoadStation> way, const RowSource &row, bool right,
    const std::function<std::optional<double>(const glm::dvec2 &)> &ground);

// A model over the whole of a run, from its first place towards its last.
Standing Across(std::span<const RoadStation> way);

// The angles about X, Y and Z a scene file turns an entity by for those axes
// (Scene::TransformComponent::rotation).
glm::dvec3 AnglesOf(const glm::dmat3 &turn);
} // namespace Jettison::Cook
