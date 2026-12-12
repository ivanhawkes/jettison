#pragma once

#include <entt/entt.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Jettison::Transit
{
// Links between places, any game's (docs/transit.md): a ferry route opened mid-game, a bridge built
// between two islands, a pair of teleporters a player sets down. A link is an entity with a Link, so
// it is the world's state, not a definition: joined while the world runs, saved, hashed and replayed
// with it, and gone with its entity. How a trip crosses a link (a portal, a passage) is the game's.

// A named place in a frame (Sim::InFrame): a door, a jetty, a platform, named as the game names a
// portal's exit. An empty name is the frame as a whole, where a route may start or end.
struct Place
{
	std::uint64_t frame{0};
	std::string name;

	bool operator==(const Place &) const = default;
};

// Two places joined both ways. Join keeps each place the end of one link at most, so a place says
// where it leads. Registered with Reflect, every field Saved, by RegisterTypes.
struct Link
{
	Place a;
	Place b;

	// Simulation seconds from entering one end to leaving the other.
	double seconds{0.0};

	bool operator==(const Link &) const = default;
};

// Makes an entity with the link, which the game's own components may join, and returns it. Throws
// std::invalid_argument, having changed nothing, for an end in no frame (Sim::kNoFrame) or of no
// name, ends the same, seconds negative or not finite, and an end that already ends a link.
entt::entity Join(entt::registry &registry, Link link);

// A link as a trip crosses it, from the end it enters at to the other.
struct Hop
{
	entt::entity link{entt::null};
	Place from;
	Place to;

	bool operator==(const Hop &) const = default;
};

// The link the place is an end of, entered there; none if it ends none. Of several, which only links
// not joined by Join can be, the first in entity order.
std::optional<Hop> Through(const entt::registry &registry, const Place &place);

// What crossing a frame from one named place to another costs, in simulation seconds as a link's,
// never negative. The game's; not asked of a frame as a whole, which costs nothing to cross from or
// to.
using CrossingCost =
    std::function<double(std::uint64_t frame, std::string_view from, std::string_view to)>;

struct Route
{
	// The links crossed, in order; none for a route within one frame.
	std::vector<Hop> hops;

	// The links' seconds and the crossings between them.
	double seconds{0.0};

	bool operator==(const Route &) const = default;
};

// The quickest route between two places over the links as the registry has them now, or none if no
// links join their frames. Its graph is the places: each link joins its ends at its seconds, and in a
// frame every place leads to every other at the crossing's cost, nothing without one. A link within
// one frame is taken where it is no slower than crossing. Built from the links in entity order and
// searched by Ai::FindPath, so the same links give the same route in every run and after a load.
// Throws std::invalid_argument for a place in no frame, and as Ai::FindPath does for a link or a
// crossing whose cost is not a cost.
std::optional<Route> FindRoute(
    const entt::registry &registry, const Place &from, const Place &to,
    const CrossingCost &crossing = {});
} // namespace Jettison::Transit
