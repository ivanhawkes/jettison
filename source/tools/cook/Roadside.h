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
// What a road has besides its ground (docs/terrain.md, "Bridges, tunnels, and what stands beside a
// road"): the bridges it goes over, the tunnels it goes through, and the models that stand in rows
// along it. Each kind is a file of its own, that a road's nodes name.
inline constexpr std::string_view kBridgesDirectory = "defs/bridges/";
inline constexpr std::string_view kTunnelsDirectory = "defs/tunnels/";
inline constexpr std::string_view kRoadsideDirectory = "defs/roadside/";

// A corner of a bridge's or a tunnel's cross-section, in metres: out from the road's edge, below nought
// under the road, and up from its surface there.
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

// A tunnel is built along the road, with a wall over each of its mouths that holds the hill back.
struct TunnelSource
{
	std::string path;

	// The library material of all but the road in it, and the outline of the right side of its room:
	// from the road's edge, up its side and in over the road. The left is the same, and the two are
	// joined overhead.
	std::string material;
	std::vector<BridgeCorner> outline;

	// How far the walls at its mouths stand over the room, and over the ground behind them, in metres.
	double parapet{0.6};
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
TunnelSource ReadTunnel(std::string_view text, const std::string &path);
RowSource ReadRow(std::string_view text, const std::string &path);

// What a bridge or a tunnel is laid of, by names in the library, and the metres a repeat of each
// covers. A strip has its texture once over the road's width.
struct DeckMaterials
{
	std::string road;
	double roadRepeat{1.0};
	bool strip{false};
	std::string rest;
	double restRepeat{1.0};
};

// A bridge's or a tunnel's shape, from its origin, where the road's middle line comes onto it: the road
// on it, and then the rest, and last the walls at a tunnel's mouths.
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

// The ground's height at a place, none where there is no ground.
using GroundHeight = std::function<std::optional<double>(const glm::dvec2 &)>;

// How far into a tunnel the walls at its mouths go, over ground of a sample so many metres apart.
double MouthDepth(double spacing);

// Built along the places of one tunnel of a road, as a bridge is, but that its sides face in. The walls
// at its mouths hide where the ground is cut away (kMouthLevel, Roads.h), and their tops follow the
// ground there. Throws std::runtime_error naming the tunnel for one shorter than its two mouths, or for
// an outline that crosses itself, or goes over the middle of the road.
Deck LiningOf(
    std::span<const RoadStation> way, const TunnelSource &tunnel, const DeckMaterials &materials,
    double spacing, const GroundHeight &ground);

// Where a model stands, and which way its axes are.
struct Standing
{
	glm::dvec3 place{0.0};
	glm::dmat3 turn{1.0};
};

// A row along a run of a road, on its right or its left, on the ground there, where there is any.
std::vector<Standing> RowOf(
    std::span<const RoadStation> way, const RowSource &row, bool right, const GroundHeight &ground);

// A model over the whole of a run, from its first place towards its last.
Standing Across(std::span<const RoadStation> way);

// The angles about X, Y and Z a scene file turns an entity by for those axes
// (Scene::TransformComponent::rotation).
glm::dvec3 AnglesOf(const glm::dmat3 &turn);
} // namespace Jettison::Cook
